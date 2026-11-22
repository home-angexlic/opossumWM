/* SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>

struct capture {
	struct pw_main_loop *loop;
	struct pw_stream *stream;
	struct spa_video_info_raw format;
	const char *kind;
	unsigned int frames;
	bool found_window, found_changes, passed;
	uint64_t first_hash;
};

static void state_changed(void *data, enum pw_stream_state old,
		enum pw_stream_state state, const char *error) {
	(void)old;
	struct capture *capture = data;
	if (state == PW_STREAM_STATE_ERROR) {
		fprintf(stderr, "PipeWire stream: %s\n", error);
		pw_main_loop_quit(capture->loop);
	}
}

static void format_changed(void *data, uint32_t id, const struct spa_pod *param) {
	struct capture *capture = data;
	if (id == SPA_PARAM_Format && param != NULL) {
		spa_format_video_raw_parse(param, &capture->format);
	}
}

static void process_frame(void *data) {
	struct capture *capture = data;
	struct pw_buffer *frame = pw_stream_dequeue_buffer(capture->stream);
	if (frame == NULL) {
		return;
	}
	if (frame->buffer->n_datas != 1 || frame->buffer->datas[0].chunk == NULL) {
		pw_stream_queue_buffer(capture->stream, frame);
		return;
	}
	const struct spa_data *plane = &frame->buffer->datas[0];
	const struct spa_chunk *chunk = plane->chunk;
	uint32_t width = capture->format.size.width, height = capture->format.size.height;
	if (plane->data == NULL || (chunk->flags & SPA_CHUNK_FLAG_CORRUPTED) ||
			width == 0 || height == 0 || chunk->stride <= 0 ||
			(uint64_t)width * 4 > (uint32_t)chunk->stride ||
			(uint64_t)chunk->offset + (uint64_t)chunk->stride * height > plane->maxsize ||
			(uint64_t)chunk->stride * height > chunk->size) {
		pw_stream_queue_buffer(capture->stream, frame);
		return;
	}

	const uint8_t *pixels = (const uint8_t *)plane->data + chunk->offset;
	uint64_t hash = 0;
	bool found_overlay = false;
	for (uint32_t y = 0; y < height; y += 3) {
		const uint8_t *row = pixels + (size_t)y * chunk->stride;
		for (uint32_t x = 0; x < width; x += 3) {
			const uint8_t *pixel = row + x * 4;
			uint32_t rgb = (uint32_t)pixel[2] << 16 | (uint32_t)pixel[1] << 8 | pixel[0];
			capture->found_window |= rgb == 0x253e5b;
			found_overlay |= rgb == 0xa42149;
			hash = hash * 31 + rgb;
		}
	}
	pw_stream_queue_buffer(capture->stream, frame);

	bool is_window = strcmp(capture->kind, "window") == 0;
	if ((is_window && (found_overlay || width >= 1100 || height >= 740)) ||
			(!is_window && (width != 1100 || height != 740))) {
		fputs("Captured unexpected dimensions or unrelated window pixels\n", stderr);
		pw_main_loop_quit(capture->loop);
		return;
	}
	if (capture->frames++ == 0) {
		capture->first_hash = hash;
	} else if (hash != capture->first_hash) {
		capture->found_changes = true;
	}
	if (capture->frames >= 30 && capture->found_window && capture->found_changes) {
		printf("PASS: %s portal capture delivered %u frames with changing content (%ux%u)\n",
			capture->kind, capture->frames, width, height);
		capture->passed = true;
		pw_main_loop_quit(capture->loop);
	}
}

static const struct pw_stream_events stream_events = {
	PW_VERSION_STREAM_EVENTS,
	.state_changed = state_changed,
	.param_changed = format_changed,
	.process = process_frame,
};

int main(int argc, char **argv) {
	if (argc != 5) {
		fputs("Usage: portal-stream REMOTE_FD NODE SERIAL monitor|window\n", stderr);
		return EXIT_FAILURE;
	}

	pw_init(NULL, NULL);
	struct capture capture = {.kind = argv[4]};
	capture.loop = pw_main_loop_new(NULL);
	struct pw_context *context = pw_context_new(pw_main_loop_get_loop(capture.loop), NULL, 0);
	struct pw_core *core = pw_context_connect_fd(context, atoi(argv[1]), NULL, 0);
	if (core == NULL) {
		fputs("Could not connect to the portal's PipeWire remote\n", stderr);
		goto finish;
	}

	struct pw_properties *properties = pw_properties_new(PW_KEY_MEDIA_TYPE, "Video",
		PW_KEY_MEDIA_CATEGORY, "Capture", PW_KEY_MEDIA_ROLE, "Screen", NULL);
	uint32_t target = (uint32_t)strtoul(argv[2], NULL, 10);
	if (*argv[3] != '\0') {
		pw_properties_set(properties, PW_KEY_TARGET_OBJECT, argv[3]);
		target = PW_ID_ANY;
	}

	capture.stream = pw_stream_new(core, "opossumWM portal smoke test", properties);
	struct spa_hook listener;
	pw_stream_add_listener(capture.stream, &listener, &stream_events, &capture);

	uint8_t storage[256];
	struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(storage, sizeof(storage));
	const struct spa_pod *format = spa_format_video_raw_build(&builder, SPA_PARAM_EnumFormat,
		&(struct spa_video_info_raw){.format = SPA_VIDEO_FORMAT_BGRx});
	if (pw_stream_connect(capture.stream, PW_DIRECTION_INPUT, target,
			PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS, &format, 1) == 0) {
		pw_main_loop_run(capture.loop);
	}
	pw_stream_destroy(capture.stream);
	pw_core_disconnect(core);
finish:
	pw_context_destroy(context);
	pw_main_loop_destroy(capture.loop);
	pw_deinit();
	return capture.passed ? EXIT_SUCCESS : EXIT_FAILURE;
}

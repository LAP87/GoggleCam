# GoggleCam — host build + tests (no device required)
#
#   make test          host unit/integration tests
#   make host          build host gogglecam_capture + fixture helper
#   make device        cross-build aarch64/bionic device binary (NDK or Docker)
#   make mod           cross-build aarch64/bionic mod_gogglecam.so
#   make clean

CC ?= cc
CFLAGS ?= -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-clobbered -std=c11 -D_GNU_SOURCE
CPPFLAGS += -Isrc
LDLIBS ?= -ljpeg -lpthread

BUILD := build

CANVAS_SRC := src/canvas/canvas_shm.c
RECORDER_SRC := src/capture/recorder.c
PIP_SRC := src/compositor/pip_compose.c
UVC_PROTO_SRC := src/uvc/uvc_proto.c
MJPEG_SRC := src/decode/mjpeg_decode.c
UVC_SRC := src/uvc/uvc_capture.c
V4L2_SRC := src/uvc/v4l2_capture.c
MOD_CORE_SRC := src/mod/mod_core.c

TESTS := test_v4l2 test_uvc_proto test_canvas test_pip test_mjpeg test_mod_core test_recorder

.PHONY: all host device mod test clean

all: host

host: $(BUILD)/gogglecam_capture_host

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/gogglecam_capture_host: device/gogglecam_capture.c $(CANVAS_SRC) $(RECORDER_SRC) $(PIP_SRC) \
		$(UVC_PROTO_SRC) $(MJPEG_SRC) $(UVC_SRC) $(V4L2_SRC) $(MOD_CORE_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/test_v4l2: tests/test_v4l2.c $(V4L2_SRC) $(UVC_PROTO_SRC) $(UVC_SRC) tinkerglass/yuyv.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $(filter %.c,$^) -Wl,--wrap=ioctl

$(BUILD)/test_uvc_proto: tests/test_uvc_proto.c $(UVC_PROTO_SRC) $(UVC_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^

$(BUILD)/test_canvas: tests/test_canvas.c $(CANVAS_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/test_pip: tests/test_pip.c $(PIP_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^

$(BUILD)/test_mjpeg: tests/test_mjpeg.c $(MJPEG_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/test_mod_core: tests/test_mod_core.c $(MOD_CORE_SRC) $(PIP_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD)/test_recorder: tests/test_recorder.c $(RECORDER_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^

$(BUILD)/libgc_fake_hal.so: tests/fake_hal.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC -shared -o $@ $<

$(BUILD)/mod_gogglecam_host.so: src/mod/gogglecam_mod.c $(MOD_CORE_SRC) $(CANVAS_SRC) $(PIP_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC -shared -o $@ $^ -ldl

$(BUILD)/test_mod_integration: tests/test_mod_integration.c $(CANVAS_SRC) $(PIP_SRC) $(MOD_CORE_SRC) $(BUILD)/libgc_fake_hal.so | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ tests/test_mod_integration.c $(CANVAS_SRC) $(PIP_SRC) $(MOD_CORE_SRC) -L$(BUILD) -lgc_fake_hal -Wl,-rpath,'$$ORIGIN' -lpthread

$(BUILD)/make_fixture: tests/make_fixture.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $< $(LDLIBS)

$(BUILD)/check_canvas: tests/check_canvas.c $(CANVAS_SRC) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $^ $(LDLIBS)

test: $(addprefix $(BUILD)/,$(TESTS)) host $(BUILD)/make_fixture $(BUILD)/check_canvas \
		$(BUILD)/mod_gogglecam_host.so $(BUILD)/libgc_fake_hal.so $(BUILD)/test_mod_integration
	@set -e; for t in $(TESTS); do \
		echo "== $$t"; ./$(BUILD)/$$t; \
	done
	@echo "== test_pipeline"; sh tests/test_pipeline.sh
	@echo "== test_mod_integration"; sh tests/test_mod_integration.sh

device:
	./device/build.sh

mod:
	./src/mod/build.sh

clean:
	rm -rf $(BUILD)

# Run in a checkout under Tinkerglass mods-external/.
TG_ROOT ?= ../..
.PHONY: test-tinkerglass
test-tinkerglass: $(BUILD)/make_fixture
	$(CC) $(CPPFLAGS) $(CFLAGS) -Igen -I$(TG_ROOT)/device/sdk -I$(TG_ROOT)/device/lib/ui \
		-o $(BUILD)/test_tinkerglass tests/test_tinkerglass.c $(MJPEG_SRC) $(LDLIBS)
	$(BUILD)/make_fixture $(BUILD)/preview.fixture 1 320 240
	$(BUILD)/test_tinkerglass

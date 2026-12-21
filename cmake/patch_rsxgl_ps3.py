#!/usr/bin/env python3
from pathlib import Path
import re
import sys

path = Path(sys.argv[1] if len(sys.argv) > 1 else "src/library/egl.c")
source = path.read_text()

# The C implementation calls back into Luanti's PS3 boot logger.
video_header = "#include <sysutil/video.h>"
# RSXGL supports a newer PS3Aqua video_out API, but this target is
# built against PSL1GHT. Force the same sysutil/video.h API used by the
# working native Pong program; otherwise __has_include may select a
# different videoOutGetState import on toolchains that expose video_out.h.
compat_block = """#if __has_include(<sysutil/video_out.h>)
// Compatibility for PS3Aqua PSL1GHT
#include <sysutil/video_out.h>
#define videoState videoOutState
#define videoResolution videoOutResolution
#define videoConfiguration videoOutConfiguration

#define videoGetState videoOutGetState
#define videoGetResolution videoOutGetResolution
#define videoConfigure videoOutConfigure

#define VIDEO_BUFFER_FORMAT_XRGB VIDEO_OUT_BUFFER_FORMAT_XRGB
#define VIDEO_ASPECT_AUTO VIDEO_OUT_ASPECT_AUTO
#else
#include <sysutil/video.h>
#endif"""
compat_count = source.count(compat_block)
header_count = source.count(video_header)
if compat_count == 1 and header_count == 0:
    # Normal path: this script owns the conversion from RSXGL's optional
    # PS3Aqua/PSL1GHT block to the PSL1GHT import.
    source = source.replace(compat_block, video_header, 1)
elif compat_count == 0 and header_count == 1:
    # The workflow may have already selected the PSL1GHT header before
    # invoking this script. Treat that as the same normalized state.
    pass
else:
    raise SystemExit(
        "Expected one unmodified RSXGL video compatibility block or one "
        "already-selected PSL1GHT video header (blocks=%d, headers=%d)"
        % (compat_count, header_count)
    )

if source.count(video_header) != 1:
    raise SystemExit("Expected exactly one PSL1GHT video header include")
if "#include <stdio.h>\n#include <string.h>" not in source:
    source = source.replace(video_header, video_header + "\n#include <stdio.h>", 1)
if any(name in source for name in (
        "videoOutGetState", "videoOutGetResolution", "videoOutConfigure")):
    raise SystemExit("PS3Aqua video API aliases remain in RSXGL EGL source")

logger_decl = 'extern void ps3_boot_mark_c(const char *message);'
logger_count = source.count(logger_decl)
if logger_count == 0:
    source = source.replace(
        video_header, video_header + "\n" + logger_decl, 1
    )
elif logger_count != 1:
    raise SystemExit("Expected at most one PS3 boot logger declaration")

def replace_once(old, new, label):
    global source
    count = source.count(old)
    if count != 1:
        raise SystemExit("%s: expected one match, got %d" % (label, count))
    source = source.replace(old, new, 1)

# Use a conservative PS3 allocation profile: 32 MiB of 1 MiB-aligned
# shared IO memory and a 1 MiB command buffer. Keep the sizes explicit so
# RSXGL does not silently fall back to its much smaller 4 MiB default.
replace_once(
    "static int rsxegl_initialized = 0;",
    """static int rsxegl_initialized = 0;
static int rsxegl_gcm_initialized = 0;
static int rsxegl_video_ready = 0;
int rsxglPreparePS3Video(void);""",
    "RSX bootstrap state"
)

display_start = source.index("EGLAPI EGLDisplay EGLAPIENTRY\neglGetDisplay(")
display_end = source.index("\n}\n", display_start) + 3
source = source[:display_start] + """EGLAPI EGLDisplay EGLAPIENTRY
eglGetDisplay(EGLNativeDisplayType display_id)
{
  if(display_id != EGL_DEFAULT_DISPLAY) {
    RSXEGL_ERROR(EGL_BAD_PARAMETER,EGL_NO_DISPLAY);
  }

  ps3_boot_mark_c("G1 before prepared RSX/video mode");
  if(rsxglPreparePS3Video() != 0) {
    ps3_boot_mark_c("G2 RSX/video preparation failed");
    RSXEGL_ERROR(EGL_BAD_ALLOC,EGL_NO_DISPLAY);
  }
  ps3_boot_mark_c("G3 prepared RSX/video mode ready");

  RSXEGL_NOERROR(&rsxegl_display);
}
""" + source[display_end:]

replace_once(
    "static struct pipe_screen * rsx_screen = 0;",
    """static struct pipe_screen * rsx_screen = 0;

int rsxglPreparePS3Video(void)
{
  int ret;

  if(!rsxegl_gcm_initialized) {
    rsxgl_init_parameters.gcm_buffer_size = 32u * 1024u * 1024u;
    rsxgl_init_parameters.command_buffer_length = 0x40000u;
    rsx_shared_memory = memalign(1024*1024,rsxgl_init_parameters.gcm_buffer_size);
    if(rsx_shared_memory == 0) {
      ps3_boot_mark_c("G4 RSX shared-memory allocation failed");
      return -1;
    }

    ps3_boot_mark_c("G5 before rsxInit");
    ret = rsxInit(&rsx_gcm_context,
        rsxgl_init_parameters.command_buffer_length * sizeof(uint32_t),
        rsxgl_init_parameters.gcm_buffer_size,rsx_shared_memory);
    if(ret != 0 || rsx_gcm_context == 0) {
      ps3_boot_mark_c("G6 rsxInit failed");
      return -2;
    }
    rsxegl_gcm_initialized = 1;
    ps3_boot_mark_c("G6 after rsxInit: GCM and RSX heap ready");
  }

  if(!rsxegl_video_ready) {
    char video_state_log[256];
    char raw_state_log[160];
    unsigned char *state_bytes = (unsigned char *)&rsxegl_display.state;
    size_t state_i;
    int device_count;
    int avail_1080, avail_720, avail_576, avail_480;

    memset(&rsxegl_display.state, 0xAA, sizeof(rsxegl_display.state));
    ps3_boot_mark_c("V0 before videoGetState (after rsxInit; state prefilled AA)");
    ret = videoGetState(0,0,&rsxegl_display.state);
    snprintf(video_state_log, sizeof(video_state_log),
        "V1 videoGetState ret=%d state=%u resolution_id=%u",
        ret, (unsigned)rsxegl_display.state.state,
        (unsigned)rsxegl_display.state.displayMode.resolution);
    ps3_boot_mark_c(video_state_log);

    raw_state_log[0] = '\\0';
    for(state_i = 0; state_i < sizeof(rsxegl_display.state); ++state_i) {
      char byte_text[4];
      snprintf(byte_text, sizeof(byte_text), "%02X", state_bytes[state_i]);
      if(state_i != 0) strncat(raw_state_log, " ", sizeof(raw_state_log) - strlen(raw_state_log) - 1);
      strncat(raw_state_log, byte_text, sizeof(raw_state_log) - strlen(raw_state_log) - 1);
    }
    ps3_boot_mark_c(raw_state_log);

    if(ret != 0) {
      ps3_boot_mark_c("V1A videoGetState returned an error");
      return -3;
    }

    device_count = videoGetNumberOfDevice(VIDEO_PRIMARY);
    snprintf(video_state_log, sizeof(video_state_log),
        "V2 videoGetNumberOfDevice ret/count=%d", device_count);
    ps3_boot_mark_c(video_state_log);
    if(device_count <= 0) {
      ps3_boot_mark_c("V2B no primary video device detected");
      return -4;
    }

    avail_1080 = videoGetResolutionAvailability(VIDEO_PRIMARY, VIDEO_RESOLUTION_1080, VIDEO_ASPECT_AUTO, 0);
    avail_720 = videoGetResolutionAvailability(VIDEO_PRIMARY, VIDEO_RESOLUTION_720, VIDEO_ASPECT_AUTO, 0);
    avail_576 = videoGetResolutionAvailability(VIDEO_PRIMARY, VIDEO_RESOLUTION_576, VIDEO_ASPECT_AUTO, 0);
    avail_480 = videoGetResolutionAvailability(VIDEO_PRIMARY, VIDEO_RESOLUTION_480, VIDEO_ASPECT_AUTO, 0);
    snprintf(video_state_log, sizeof(video_state_log),
        "V2A resolution availability ret: 1080=%d 720=%d 576=%d 480=%d",
        avail_1080, avail_720, avail_576, avail_480);
    ps3_boot_mark_c(video_state_log);

    // Match the working PS3 Pong path: videoGetState() may return a
    // usable current display mode even when this state byte is not ENABLED.
    // Trust the detected primary device plus the reported/available mode
    // below; do not reject the display solely on this state field.
    if(rsxegl_display.state.state != VIDEO_STATE_ENABLED) {
      ps3_boot_mark_c("V2B state byte is not ENABLED; continuing with detected display mode");
    }

    ps3_boot_mark_c("V3 before local video resolution mapping");
    switch(rsxegl_display.state.displayMode.resolution) {
      case VIDEO_RESOLUTION_1080:
        if(avail_1080 <= 0) {
          ps3_boot_mark_c("V3A current 1080p mode is not available");
          return -5;
        }
        rsxegl_display.resolution.width = 1920;
        rsxegl_display.resolution.height = 1080;
        break;
      case VIDEO_RESOLUTION_720:
        if(avail_720 <= 0) {
          ps3_boot_mark_c("V3A current 720p mode is not available");
          return -5;
        }
        rsxegl_display.resolution.width = 1280;
        rsxegl_display.resolution.height = 720;
        break;
      case VIDEO_RESOLUTION_480:
        if(avail_480 <= 0) {
          ps3_boot_mark_c("V3A current 480p mode is not available");
          return -5;
        }
        rsxegl_display.resolution.width = 720;
        rsxegl_display.resolution.height = 480;
        break;
      case VIDEO_RESOLUTION_576:
        if(avail_576 <= 0) {
          ps3_boot_mark_c("V3A current 576p mode is not available");
          return -5;
        }
        rsxegl_display.resolution.width = 720;
        rsxegl_display.resolution.height = 576;
        break;
      case VIDEO_RESOLUTION_1600x1080:
        rsxegl_display.resolution.width = 1600;
        rsxegl_display.resolution.height = 1080;
        break;
      case VIDEO_RESOLUTION_1440x1080:
        rsxegl_display.resolution.width = 1440;
        rsxegl_display.resolution.height = 1080;
        break;
      case VIDEO_RESOLUTION_1280x1080:
        rsxegl_display.resolution.width = 1280;
        rsxegl_display.resolution.height = 1080;
        break;
      case VIDEO_RESOLUTION_960x1080:
        rsxegl_display.resolution.width = 960;
        rsxegl_display.resolution.height = 1080;
        break;
      default:
        ps3_boot_mark_c("V4 unsupported PS3 video resolution ID");
        return -5;
    }
    ps3_boot_mark_c("V4 after local video resolution mapping");
    rsxegl_video_ready = 1;
  }

  return 0;
}""",
    "early RSX bootstrap helper"
)

init_start = source.index("EGLAPI EGLBoolean EGLAPIENTRY\neglInitialize(")
init_end = source.index("\n#define RSXEGL_CHECK_INITIALIZED(RETURN)", init_start)
source = source[:init_start] + """EGLAPI EGLBoolean EGLAPIENTRY
eglInitialize(EGLDisplay dpy,EGLint * major,EGLint * minor)
{
  RSXEGL_CHECK_DISPLAY(dpy,EGL_FALSE);

  if(!rsxegl_gcm_initialized || !rsxegl_video_ready) {
    if(rsxglPreparePS3Video() != 0) {
      RSXEGL_ERROR(EGL_BAD_ALLOC,EGL_FALSE);
    }
  }

  if(rsxegl_initialized == 0) {
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    gcmResetFlipStatus();

    ps3_boot_mark_c("G7 before nvfx_screen_create");
    rsx_screen = nvfx_screen_create(0);
    ps3_boot_mark_c("G8 after nvfx_screen_create");
    if(rsx_screen == 0) {
      RSXEGL_ERROR(EGL_BAD_ALLOC,EGL_FALSE);
    }

    rsxegl_initialized = 1;
  }

  if(major != 0) *major = 1;
  if(minor != 0) *minor = 4;

  RSXEGL_NOERROR(EGL_TRUE);
}
""" + source[init_end:]

# RSXGL's function table is grouped by API family, not sorted by name.
# eglGetProcAddress() currently feeds that unsorted table to bsearch(), whose
# result is undefined unless the table is strcmp-sorted. This can return a
# different GL function (or NULL) for valid names such as glGetString.
map_start = source.index("static const egl_function egl_function_map[]")
map_end = source.index("\n};", map_start)
map_block = source[map_start:map_end]
map_names = re.findall(r"PROC\\(([^)]+)\\)", map_block)
if not map_names:
    raise SystemExit("Could not inspect RSXGL EGL procedure map")
for required_proc in ("glGetString", "glGetIntegerv"):
    if map_names.count(required_proc) != 1:
        raise SystemExit("Expected exactly one " + required_proc + " entry in RSXGL EGL map")

map_is_sorted = all(map_names[i - 1] <= map_names[i] for i in range(1, len(map_names)))
lookup_signature = (
    "EGLAPI __eglMustCastToProperFunctionPointerType EGLAPIENTRY\\n"
    "eglGetProcAddress(const char *procname)"
)
lookup_start = source.index(lookup_signature)
lookup_end = source.index("\\n}", lookup_start) + 2
lookup_body = source[lookup_start:lookup_end]
if "bsearch(&search" in lookup_body:
    fixed_lookup = """EGLAPI __eglMustCastToProperFunctionPointerType EGLAPIENTRY
eglGetProcAddress(const char *procname)
{
    size_t i;

    if (procname == NULL)
        return NULL;

    // The map is not guaranteed to be sorted; use an exact linear lookup.
    for (i = 0; i < NUM_PROCS; ++i) {
        if (strcmp(procname, egl_function_map[i].name) == 0)
            return egl_function_map[i].function;
    }
    return NULL;
}"""
    source = source[:lookup_start] + fixed_lookup + source[lookup_end:]
elif "strcmp(procname, egl_function_map[i].name)" not in lookup_body:
    raise SystemExit("RSXGL eglGetProcAddress has an unrecognized lookup implementation")

if "bsearch(&search" in source[lookup_start:lookup_start + len(fixed_lookup) if "fixed_lookup" in locals() else lookup_end]:
    raise SystemExit("RSXGL eglGetProcAddress still uses bsearch")
if "strcmp(procname, egl_function_map[i].name)" not in source:
    raise SystemExit("RSXGL exact procedure lookup was not installed")
print(
    "RSXGL EGL lookup fixed: %d entries, source map %s; exact linear lookup enabled"
    % (len(map_names), "sorted" if map_is_sorted else "UNSORTED")
)

if "ps3_get_cached_video_info" in source:
    raise SystemExit("Legacy cached-video callback remains in RSXGL")
if "int r = gcmInitBodyEx(" in source:
    raise SystemExit("EGL still initializes a second GCM context directly")
if "rsxInit(&rsx_gcm_context" not in source:
    raise SystemExit("RSXGL does not use PSL1GHT rsxInit")
if "videoGetState(0,0,&rsxegl_display.state)" not in source:
    raise SystemExit("PSL1GHT video state query is missing")
path.write_text(source)
print("RSXGL patched: rsxInit() precedes videoGetState(); display resolution is mapped locally without videoGetResolution()")

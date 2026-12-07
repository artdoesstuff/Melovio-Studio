#include "masl.h"
#include <cstdio>
#include <cstring>

static const char* kSampleMasl = R"MASL(
canvas 1920x1080 @ 60fps

palette {
  paper:  #F2EEE5
  ink:    #1A1C22
  signal: #E24A33
}

rig Runner(x, y, s) {
  translate(x, y)
  scale(s)
  rounded_rect(-28, -90, 56, 90, r: 14, fill: signal, stroke: ink, width: 4)
  circle(0, -122, r: 24, fill: ink)
}

shot "01_rooftop" (3.0s) {
  camera {
    zoom: 1.0 -> 1.15 over 0.0s..3.0s ease cubic_out
    pan:  (0, 0) -> (90, -25) over 0.2s..2.8s ease sine_inout
  }

  layer bg {
    fill(paper)
    rect(0, 820, 1920, 260, fill: ink)
  }

  layer action {
    let px = 180 -> 1140 over 0.1s..2.4s ease quint_out
    let py = 820 - abs(sin(time * 10.0)) * 45
    Runner(px, py, 1.0)
  }

  post {
    grain(0.03, seed: frame)
    letterbox(2.35, color: #000000)
  }

  caption "SCENE 01 — ROOFTOP CHASE" (0.3s..2.5s)
}
)MASL";

int main() {
    masl_engine_t* engine = masl_create(2 * 1024 * 1024);

    if (!masl_compile(engine, kSampleMasl, std::strlen(kSampleMasl))) {
        std::fprintf(stderr, "Compile error: %s\n", masl_get_error(engine));
        masl_destroy(engine);
        return 1;
    }

    masl_info_t info = masl_get_info(engine);
    std::printf("Compiled Melovio: %ux%u @ %.0ffps (%.2fs, %u shots)\n",
                info.width, info.height, info.fps,
                info.total_duration_sec, info.shot_count);

    // Inside your host app's real-time OpenGL render loop:
    // masl_gl_renderer_t* gl = masl_gl_create(info.width, info.height);
    const void* pkt = masl_eval_frame(engine, 1.25f);
    if (pkt) {
        std::printf("Frame @ 1.25s evaluated | Active caption: \"%s\"\n",
                    masl_get_active_caption(engine));
        // masl_gl_render(gl, pkt);
        // GLuint tex_id = masl_gl_get_output_texture(gl);
    }

    masl_destroy(engine);
    return 0;
}
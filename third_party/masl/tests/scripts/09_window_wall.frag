#version 330 core
// Rippling wall of windows. p0 = cell size, p1 = ripple, p2 = time, p3 = palette size
uniform sampler2D uTex0;
uniform vec4 uParams[4];
uniform vec4 uColors[8];
in vec2 vPos;
out vec4 oColor;

void main() {
    float cell = max(uParams[0].x, 1.0);
    vec2  p = vPos + uParams[0].y * sin(vPos.yx / 40.0 + uParams[0].z);
    ivec2 id = ivec2(floor(p / cell));
    vec2  f  = fract(p / cell);
    int   n  = max(int(uParams[0].w), 1);
    vec3  col = uColors[(id.x + id.y * 2 + 1000 * n) % n].rgb;
    // textureLod avoids mipmap seams where fract() wraps
    vec4  s = textureLod(uTex0, vec2(f.x, (f.y - 0.15) / 0.85), 0.0);
    if (f.y < 0.15) col *= 0.7;
    else            col = mix(col, s.rgb, s.a);
    if (min(f.x, f.y) < 0.04 || max(f.x, f.y) > 0.96) col = vec3(0.08, 0.05, 0.19);
    oColor = vec4(col, 1.0);
}

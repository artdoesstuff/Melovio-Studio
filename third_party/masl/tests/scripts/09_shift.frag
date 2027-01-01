#version 330 core
// Shifts the picture right by p0 (0..1 of the width)
uniform sampler2D uTex;
uniform vec4 uParams;
in vec2 vUV;
out vec4 oColor;

void main() {
    vec2 uv = vUV - vec2(uParams.x, 0.0);
    oColor = (uv.x < 0.0) ? vec4(0.0) : texture(uTex, uv);
}

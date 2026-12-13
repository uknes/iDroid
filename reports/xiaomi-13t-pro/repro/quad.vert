#version 450
layout(push_constant) uniform PC {
    vec4 rect;   // x0, y0, x1, y1 in NDC [-1, 1]
    vec4 color;
    vec2 size;
    int mode;
    int pad;
} pc;

layout(location = 0) out vec2 vUV;

void main() {
    vec2 uv = vec2((gl_VertexIndex & 1), (gl_VertexIndex >> 1) & 1);
    vec2 pos = mix(pc.rect.xy, pc.rect.zw, uv);
    gl_Position = vec4(pos, 0.0, 1.0);
    vUV = uv;
}

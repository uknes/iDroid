#version 450
layout(push_constant) uniform PC {
    vec4 rect;
    vec4 color;
    vec2 size;
    int mode;
    int pad;
} pc;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

void main() {
    if (pc.mode == 0) {
        outColor = pc.color;
    } else if (pc.mode == 1) {
        ivec2 cell = ivec2(gl_FragCoord.xy) / 32;
        bool odd = ((cell.x + cell.y) & 1) != 0;
        outColor = odd ? pc.color : vec4(0.1, 0.2, 0.3, 1.0);
    } else {
        vec2 g = clamp(gl_FragCoord.xy / max(pc.size, vec2(1.0)), 0.0, 1.0);
        outColor = vec4(g.x, g.y, 1.0 - g.x, 0.25 + 0.75 * g.y);
    }
}

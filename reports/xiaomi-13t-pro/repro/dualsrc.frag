#version 450
layout(push_constant) uniform PC {
    vec4 rect;
    vec4 color0;
    vec4 color1;
} pc;
layout(location = 0, index = 0) out vec4 out0;
layout(location = 0, index = 1) out vec4 out1;
void main() {
    out0 = pc.color0;
    out1 = pc.color1;
}

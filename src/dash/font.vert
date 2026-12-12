#version 450
layout(location = 0) in vec2 a_position;
layout(location = 1) in vec4 a_color;
layout(location = 2) in vec2 a_uv;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_color;
layout(push_constant) uniform Push { vec4 screen; } pc;

void main()
{
        float x = a_position.x / pc.screen.x * 2.0 - 1.0;
        float y = 1.0 - a_position.y / pc.screen.y * 2.0;
        float sx = pc.screen.z > 0.0 ? pc.screen.z : 1.0;
        float sy = pc.screen.w > 0.0 ? pc.screen.w : 1.0;
        gl_Position = vec4(x * sx, y * sy, 0.0, 1.0);
        v_uv = a_uv;
        v_color = a_color;
}

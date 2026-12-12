#version 450
layout(location = 0) in vec2 a_position;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_tint;
layout(push_constant) uniform Push { vec4 rect; vec4 screen; vec4 uv; vec4 tint; } pc;

void main()
{
        float x = (pc.rect.x + a_position.x * pc.rect.z) / pc.screen.x * 2.0 - 1.0;
        float y = 1.0 - (pc.rect.y + a_position.y * pc.rect.w) / pc.screen.y * 2.0;
        float sx = pc.screen.z > 0.0 ? pc.screen.z : 1.0;
        float sy = pc.screen.w > 0.0 ? pc.screen.w : 1.0;
        gl_Position = vec4(x * sx, y * sy, 0.0, 1.0);
        v_uv = pc.uv.xy + a_position * pc.uv.zw;
        v_tint = pc.tint;
}

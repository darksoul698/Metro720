#version 450
// A unit square, placed by pixels: rect is x, y, width and height from the screen's top left; screen is the screen's
// width and height; uv is the part of the texture shown: its first u and v, then how far it runs across and down;
// tint multiplies the colour, its alpha fading the picture.
layout(location = 0) in vec2 a_position;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_tint;
layout(push_constant) uniform Push { vec4 rect; vec4 screen; vec4 uv; vec4 tint; } pc;

void main()
{
	float x = (pc.rect.x + a_position.x * pc.rect.z) / pc.screen.x * 2.0 - 1.0;
	float y = 1.0 - (pc.rect.y + a_position.y * pc.rect.w) / pc.screen.y * 2.0;
	gl_Position = vec4(x, y, 0.0, 1.0);
	v_uv = pc.uv.xy + a_position * pc.uv.zw;
	v_tint = pc.tint;
}

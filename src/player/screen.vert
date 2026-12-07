#version 450
// A unit square placed by pixels: rect is x, y, width and height from the screen's top left; screen is the screen's
// width and height. The console puts pixel centres on whole numbers, so the square is moved half a pixel up and left:
// a picture drawn at its own size then lands texel on pixel.
layout(location = 0) in vec2 a_position;
layout(location = 0) out vec2 v_uv;
layout(push_constant) uniform Push { vec4 rect; vec4 screen; } pc;

void main()
{
	float x = (pc.rect.x + a_position.x * pc.rect.z - 0.5) / pc.screen.x * 2.0 - 1.0;
	float y = 1.0 - (pc.rect.y + a_position.y * pc.rect.w - 0.5) / pc.screen.y * 2.0;
	gl_Position = vec4(x, y, 0.0, 1.0);
	v_uv = a_position;
}

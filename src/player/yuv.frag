#version 450
// A video picture from its three planes, turned into red, green and blue.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) uniform sampler2D u_luma;
layout(set = 0, binding = 1) uniform sampler2D u_blue;
layout(set = 0, binding = 2) uniform sampler2D u_red;
// levels: what black reads in the first plane, what no colour reads in the others, how far the first is stretched, and
// how far right the colour planes are sampled. mix_of: how much the red difference adds to red, the blue and red
// differences take from green, and the blue difference adds to blue.
layout(push_constant) uniform Push { vec4 levels; vec4 mix_of; } pc;

void main()
{
	vec2 colour_uv = v_uv + vec2(pc.levels.w, 0.0);
	float y = (texture(u_luma, v_uv).r - pc.levels.x) * pc.levels.z;
	float b = texture(u_blue, colour_uv).r - pc.levels.y;
	float r = texture(u_red, colour_uv).r - pc.levels.y;
	o_color = vec4(y + pc.mix_of.x * r, y - pc.mix_of.y * b - pc.mix_of.z * r, y + pc.mix_of.w * b, 1.0);
}

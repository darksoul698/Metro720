#version 450
// The atlas holds glyphs as white with their coverage as alpha, and icons in their own colours; the vertex colour tints
// all of it.
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_color;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) uniform sampler2D u_atlas;

void main()
{
	vec4 texel = texture(u_atlas, v_uv);
	o_color = vec4(v_color.rgb * texel.rgb, v_color.a * texel.a);
}

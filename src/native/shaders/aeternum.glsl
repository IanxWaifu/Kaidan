// Azhimaou - Aeternum's cut-in for the native Vulkan renderer; the drawing
// itself is aeternum.fx, shared with OpenGL and Direct3D 11.
#version 450
#extension GL_GOOGLE_include_directive : enable
layout(push_constant) uniform PC { vec4 V[8]; };

#ifdef VS_AETERNUM
layout(location = 0) out vec2 uv;
void main() {
    vec2 k = vec2((gl_VertexIndex == 1 || gl_VertexIndex == 2 || gl_VertexIndex == 4) ? 1.0 : 0.0,
                  (gl_VertexIndex == 2 || gl_VertexIndex == 4 || gl_VertexIndex == 5) ? 1.0 : 0.0);
    uv = k;
    gl_Position = vec4(mix(V[0].xy, V[0].zw, k), 0.0, 1.0);
}
#endif

#ifdef FS_AETERNUM
layout(set = 0, binding = 0) uniform texture2D uTex;
layout(set = 1, binding = 0) uniform sampler uSmp;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 o;
vec4 T(vec2 p) { return textureLod(sampler2D(uTex, uSmp), p, 0.0); }
#define ATAN2(y, x) atan(y, x)
#include "aeternum.fx"
void main() { o = cutin(uv, gl_FragCoord.xy); }
#endif

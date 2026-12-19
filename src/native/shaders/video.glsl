// The video player's YUV to RGB pass for native Vulkan: video.cpp's kVS/kFS
// (and native/video_d3d11.cpp's port) in Vulkan GLSL. Compiled to SPIR-V by
// installer/compile_vk_shaders.py into video_spv.inc. Edit here, then run it.
#version 450

layout(push_constant) uniform Params { vec4 uOff; vec4 uCol0; vec4 uCol1; vec4 uCol2; } P;

#ifdef VS_VIDEO
layout(location = 0) out vec2 vUv;
void main() {
  // One triangle over the target: (-1,-1), (3,-1), (-1,3), as on OpenGL. The
  // planes' first row is the picture's top, and so is the target's: Vulkan's
  // clip y points down, so v is 0 at clip y -1.
  int id = gl_VertexIndex;
  vec2 a = vec2(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0);
  vUv = a * 0.5 + 0.5;
  gl_Position = vec4(a, 0.0, 1.0);
}
#endif

#ifdef FS_VIDEO
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 oColor;
layout(set = 0, binding = 0) uniform sampler2D tY;
layout(set = 0, binding = 1) uniform sampler2D tU;
layout(set = 0, binding = 2) uniform sampler2D tV;
void main() {
  vec3 yuv = vec3(texture(tY, vUv).r, texture(tU, vUv).r, texture(tV, vUv).r) - P.uOff.xyz;
  vec3 rgb = P.uCol0.xyz * yuv.x + P.uCol1.xyz * yuv.y + P.uCol2.xyz * yuv.z;
  oColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}
#endif

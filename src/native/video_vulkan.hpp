#pragma once
// The video player's GPU YUV path (video/video.cpp) on native Vulkan: the same
// calls as the Direct3D 11 version (video_d3d11.hpp). Convert stages the
// planes at once and the conversion pass runs at the start of the next frame,
// ahead of anything that draws the target.

namespace kaidan::gpu::video_vk {
struct Yuv;
Yuv* Create(int w, int h);
unsigned Target(const Yuv* y);
bool Convert(Yuv* y, const unsigned char* const planes[3], const int pitch[3],
             const float off[3], const float mat[9]);
void Destroy(Yuv* y);
}

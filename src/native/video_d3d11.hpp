#pragma once
// The video player's GPU YUV path (video/video.cpp) on Direct3D 11: the
// decoder's three 8-bit 4:2:0 planes go up as they are and one pass converts
// them into an RGBA texture of the native texture table, at the clip's own size.
// The conversion shader is a line-for-line port of the OpenGL one.

namespace kaidan::gpu::video {
struct Yuv;
// Planes for a w x h clip (chroma (w+1)/2 x (h+1)/2) and the RGBA target.
Yuv* Create(int w, int h);
// The target's texture id (gpu::TexRef / TexDelete). The caller owns it and
// releases it through textures::DeferDeleteTexture, like the OpenGL path.
unsigned Target(const Yuv* y);
// Uploads one frame's planes (rows `pitch[i]` bytes apart) and converts them.
// off/mat: the colour conversion as video.cpp's YuvCoefficients gives it
// (mat column-major: column 0 is Y, 1 is U, 2 is V).
bool Convert(Yuv* y, const unsigned char* const planes[3], const int pitch[3],
             const float off[3], const float mat[9]);
// Frees the planes and the pass (not the target; see Target).
void Destroy(Yuv* y);
}

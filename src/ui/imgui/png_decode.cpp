// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ui/imgui/imgui_draw_util.h"

#include <bimg/decode.h>
#include <bx/allocator.h>

#include <cstring>

bool decodePngRgba(const void *png, size_t pngSize, std::vector<uint8_t> &rgba, unsigned &w,
    unsigned &h) {
    rgba.clear();
    w = 0;
    h = 0;
    if (png == nullptr || pngSize == 0 || pngSize > UINT32_MAX) {
        return false;
    }
    bx::DefaultAllocator alloc;
    bimg::ImageContainer *img =
        bimg::imageParse(&alloc, png, (uint32_t)pngSize, bimg::TextureFormat::RGBA8);
    if (img == nullptr || img->m_data == nullptr || img->m_width == 0 || img->m_height == 0) {
        if (img != nullptr) {
            bimg::imageFree(img);
        }
        return false;
    }
    size_t n = (size_t)img->m_width * (size_t)img->m_height * 4;
    rgba.resize(n);
    std::memcpy(rgba.data(), img->m_data, n);
    w = img->m_width;
    h = img->m_height;
    bimg::imageFree(img);
    return true;
}

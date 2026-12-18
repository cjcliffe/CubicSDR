// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "imgui_bgfx.h"

#include <imgui.h>

#include <bgfx/bgfx.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <deja_vu_sans_mono_regular.ttf.h>
#include <deja_vu_sans_regular.ttf.h>

#include <glsl/vs_imgui.sc.bin.h>
#include <glsl/fs_imgui.sc.bin.h>
#include <essl/vs_imgui.sc.bin.h>
#include <essl/fs_imgui.sc.bin.h>
#include <mtl/vs_imgui.sc.bin.h>
#include <mtl/fs_imgui.sc.bin.h>

#include <cstring>
#include <vector>

namespace {

struct EmbeddedShader {
    bgfx::RendererType::Enum type;
    const char *name;
    const uint8_t *data;
    uint32_t size;
};

const EmbeddedShader kShaders[] = {
    {bgfx::RendererType::OpenGL, "vs_imgui", vs_imgui_glsl, (uint32_t)sizeof(vs_imgui_glsl)},
    {bgfx::RendererType::OpenGLES, "vs_imgui", vs_imgui_essl, (uint32_t)sizeof(vs_imgui_essl)},
    {bgfx::RendererType::Metal, "vs_imgui", vs_imgui_metal, (uint32_t)sizeof(vs_imgui_metal)},
    {bgfx::RendererType::OpenGL, "fs_imgui", fs_imgui_glsl, (uint32_t)sizeof(fs_imgui_glsl)},
    {bgfx::RendererType::OpenGLES, "fs_imgui", fs_imgui_essl, (uint32_t)sizeof(fs_imgui_essl)},
    {bgfx::RendererType::Metal, "fs_imgui", fs_imgui_metal, (uint32_t)sizeof(fs_imgui_metal)},
    {bgfx::RendererType::Count, nullptr, nullptr, 0},
};

bgfx::ShaderHandle loadShader(const char *name) {
    bgfx::RendererType::Enum type = bgfx::getRendererType();
    for (const EmbeddedShader *sh = kShaders; sh->type != bgfx::RendererType::Count; ++sh) {
        if (sh->type == type && std::strcmp(sh->name, name) == 0) {
            return bgfx::createShader(bgfx::makeRef(sh->data, sh->size));
        }
    }
    return BGFX_INVALID_HANDLE;
}

bgfx::ProgramHandle g_program = BGFX_INVALID_HANDLE;
bgfx::UniformHandle g_texFont = BGFX_INVALID_HANDLE;
bgfx::TextureHandle g_texWhite = BGFX_INVALID_HANDLE;
ImTextureID g_whiteTexId = ImTextureID_Invalid;
bgfx::VertexLayout g_layout;
ImGuiContext *g_ctx = nullptr;
ImFont *g_monoFont = nullptr;
ImFont *g_sansFont = nullptr;
uint32_t g_clearColor = 0x1a1a1aff;
std::vector<ImTextureID> g_atlasIds;

bgfx::TextureHandle toBgfxTexture(ImTextureID id) {
    bgfx::TextureHandle handle;
    handle.idx = (uint16_t)(uintptr_t)id;
    return handle;
}

ImTextureID toImTextureId(bgfx::TextureHandle handle) {
    return (ImTextureID)(uintptr_t)handle.idx;
}

void updateTextures(ImDrawData *drawData) {
    if (drawData->Textures == nullptr) {
        return;
    }
    for (ImTextureData *tex : *drawData->Textures) {
        if (tex->Status == ImTextureStatus_WantCreate) {
            IM_ASSERT(tex->Format == ImTextureFormat_RGBA32);
            bgfx::TextureHandle handle = bgfx::createTexture2D(
                (uint16_t)tex->Width, (uint16_t)tex->Height, false, 1, bgfx::TextureFormat::RGBA8, 0, NULL);
            const bgfx::Memory *mem = bgfx::copy(tex->GetPixels(), (uint32_t)tex->GetSizeInBytes());
            bgfx::updateTexture2D(handle, 0, 0, 0, 0, (uint16_t)tex->Width, (uint16_t)tex->Height, mem);
            tex->SetTexID(toImTextureId(handle));
            tex->SetStatus(ImTextureStatus_OK);
        } else if (tex->Status == ImTextureStatus_WantUpdates) {
            bgfx::TextureHandle handle = toBgfxTexture(tex->GetTexID());
            const ImTextureRect &r = tex->UpdateRect;
            const size_t bytesPerPixel = (size_t)tex->BytesPerPixel;
            const size_t rowBytes = (size_t)r.w * bytesPerPixel;
            const bgfx::Memory *mem = bgfx::alloc((uint32_t)(rowBytes * (size_t)r.h));
            const uint8_t *src = (const uint8_t *)tex->GetPixelsAt(r.x, r.y);
            for (int row = 0; row < r.h; row++) {
                std::memcpy(mem->data + (size_t)row * rowBytes, src + (size_t)row * tex->GetPitch(), rowBytes);
            }
            bgfx::updateTexture2D(
                handle, 0, 0, (uint16_t)r.x, (uint16_t)r.y, (uint16_t)r.w, (uint16_t)r.h, mem);
            tex->SetStatus(ImTextureStatus_OK);
        } else if (tex->Status == ImTextureStatus_WantDestroy) {
            bgfx::TextureHandle handle = toBgfxTexture(tex->GetTexID());
            if (bgfx::isValid(handle)) {
                bgfx::destroy(handle);
            }
            tex->SetTexID(ImTextureID_Invalid);
            tex->SetStatus(ImTextureStatus_Destroyed);
        }
    }
}

uint16_t clampU16(float v, uint16_t lo, uint16_t hi) {
    if (v < (float)lo) {
        v = (float)lo;
    }
    if (v > (float)hi) {
        v = (float)hi;
    }
    return (uint16_t)v;
}

} // namespace

void imguiSetClearColor(uint32_t rgba) {
    g_clearColor = rgba;
}

bool imguiInitBackend() {
    if (g_ctx != nullptr) {
        return true;
    }
    g_layout.begin()
        .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
        .end();
    g_texFont = bgfx::createUniform("s_texFont", bgfx::UniformType::Sampler);
    bgfx::ShaderHandle vsh = loadShader("vs_imgui");
    bgfx::ShaderHandle fsh = loadShader("fs_imgui");
    if (!bgfx::isValid(vsh) || !bgfx::isValid(fsh)) {
        return false;
    }
    g_program = bgfx::createProgram(vsh, fsh, true);
    if (!bgfx::isValid(g_program)) {
        bgfx::destroy(vsh);
        bgfx::destroy(fsh);
        return false;
    }
    uint32_t whitePixel = 0xFFFFFFFFu;
    g_texWhite = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0, bgfx::copy(&whitePixel, 4));
    g_whiteTexId = toImTextureId(g_texWhite);
    IMGUI_CHECKVERSION();
    g_ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(g_ctx);
    ImGuiIO &io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.BackendRendererName = "cubic_bgfx";
    io.IniFilename = nullptr;
    ImGuiStyle &style = ImGui::GetStyle();
    style.WindowRounding = 6.0f;
    style.ChildRounding = 6.0f;
    style.FrameRounding = 4.0f;
    style.PopupRounding = 6.0f;
    style.ScrollbarRounding = 4.0f;
    style.GrabRounding = 4.0f;
    style.TabRounding = 4.0f;
    io.Fonts->AddFontDefault();
    static const ImWchar kMonoRanges[] = {0x0020, 0x00FF, 0x0100, 0x024F, 0x2500, 0x257F, 0x25A0,
        0x25FF, 0xFE30, 0xFE4F, 0xFF00, 0xFFEF, 0};
    ImFontConfig monoConfig;
    monoConfig.FontDataOwnedByAtlas = false;
    monoConfig.GlyphRanges = kMonoRanges;
    g_monoFont = io.Fonts->AddFontFromMemoryTTF(
        (void *)s_dejaVuSansMonoRegularTtf, (int)sizeof(s_dejaVuSansMonoRegularTtf), 32.0f,
        &monoConfig);
    ImFontConfig sansConfig;
    sansConfig.FontDataOwnedByAtlas = false;
    sansConfig.GlyphRanges = kMonoRanges;
    g_sansFont = io.Fonts->AddFontFromMemoryTTF(
        (void *)s_dejaVuSansRegularTtf, (int)sizeof(s_dejaVuSansRegularTtf), 32.0f, &sansConfig);
    return true;
}

void imguiSetClipboardFns(ImguiClipboardGetFn getFn, ImguiClipboardSetFn setFn, void *userData) {
    if (g_ctx != nullptr) {
        ImGui::SetCurrentContext(g_ctx);
        ImGuiIO &io = ImGui::GetIO();
        io.GetClipboardTextFn = getFn;
        io.SetClipboardTextFn = setFn;
        io.ClipboardUserData = userData;
    }
}

void imguiShutdownBackend() {
    if (g_ctx != nullptr) {
        ImGui::SetCurrentContext(g_ctx);
        ImGuiPlatformIO &pio = ImGui::GetPlatformIO();
        for (ImTextureData *tex : pio.Textures) {
            if (tex->Status != ImTextureStatus_Destroyed) {
                bgfx::TextureHandle handle = toBgfxTexture(tex->GetTexID());
                if (bgfx::isValid(handle)) {
                    bgfx::destroy(handle);
                }
                tex->SetTexID(ImTextureID_Invalid);
                tex->SetStatus(ImTextureStatus_Destroyed);
            }
        }
        ImGui::DestroyContext(g_ctx);
        g_ctx = nullptr;
        g_monoFont = nullptr;
        g_sansFont = nullptr;
    }
    if (bgfx::isValid(g_texWhite)) {
        bgfx::destroy(g_texWhite);
        g_texWhite = BGFX_INVALID_HANDLE;
        g_whiteTexId = ImTextureID_Invalid;
    }
    if (bgfx::isValid(g_program)) {
        bgfx::destroy(g_program);
        g_program = BGFX_INVALID_HANDLE;
    }
    if (bgfx::isValid(g_texFont)) {
        bgfx::destroy(g_texFont);
        g_texFont = BGFX_INVALID_HANDLE;
    }
}

ImTextureRef imguiAdditiveTexture() {
    return ImTextureRef(g_whiteTexId);
}

void imguiBeginFrame(const ImguiInput &in, int width, int height, float dt, float fbScale) {
    ImGui::SetCurrentContext(g_ctx);
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)width, (float)height);
    io.DisplayFramebufferScale = ImVec2(fbScale, fbScale);
    io.DeltaTime = dt > 0.0f ? dt : 1.0f / 60.0f;
    io.AddMousePosEvent(in.mx, in.my);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, in.left);
    io.AddMouseButtonEvent(ImGuiMouseButton_Right, in.right);
    io.AddMouseButtonEvent(ImGuiMouseButton_Middle, in.middle);
    io.AddMouseWheelEvent(in.wheelX, in.wheelY);
    for (int i = 0; i < in.numKeys && i < 16; i++) {
        io.AddKeyEvent(in.keys[i].key, in.keys[i].down);
    }
    if (in.text[0] != '\0') {
        io.AddInputCharactersUTF8(in.text);
    }
    ImGui::NewFrame();
}

void imguiEndFrame(bgfx::ViewId view) {
    ImGui::SetCurrentContext(g_ctx);
    ImGui::Render();
    ImDrawData *drawData = ImGui::GetDrawData();
    updateTextures(drawData);
    g_atlasIds.clear();
    if (drawData->Textures != nullptr) {
        for (ImTextureData *tex : *drawData->Textures) {
            if (tex->Status != ImTextureStatus_Destroyed) {
                g_atlasIds.push_back(tex->GetTexID());
            }
        }
    }
    float fbW = drawData->DisplaySize.x * drawData->FramebufferScale.x;
    float fbH = drawData->DisplaySize.y * drawData->FramebufferScale.y;
    uint16_t vw = 0;
    uint16_t vh = 0;
    if (fbW > 0.0f && fbH > 0.0f) {
        vw = (uint16_t)fbW;
        vh = (uint16_t)fbH;
    }
    bgfx::setViewRect(view, 0, 0, vw, vh);
    bgfx::setViewClear(view, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, g_clearColor, 1.0f, 0);
    if (vw == 0 || vh == 0 || drawData->CmdListsCount == 0) {
        bgfx::touch(view);
        return;
    }
    glm::mat4 viewMat(1.0f);
    glm::mat4 proj = glm::ortho(drawData->DisplayPos.x, drawData->DisplayPos.x + drawData->DisplaySize.x,
        drawData->DisplayPos.y + drawData->DisplaySize.y, drawData->DisplayPos.y, -1.0f, 1.0f);
    bgfx::setViewTransform(view, glm::value_ptr(viewMat), glm::value_ptr(proj));
    glm::mat4 model(1.0f);
    float *modelPtr = glm::value_ptr(model);

    for (int n = 0; n < drawData->CmdListsCount; n++) {
        const ImDrawList *list = drawData->CmdLists[n];
        uint32_t vtxCount = (uint32_t)list->VtxBuffer.Size;
        uint32_t idxCount = (uint32_t)list->IdxBuffer.Size;
        if (vtxCount == 0 || idxCount == 0) {
            continue;
        }
        bgfx::TransientVertexBuffer tvb;
        bgfx::TransientIndexBuffer tib;
        bgfx::allocTransientVertexBuffer(&tvb, vtxCount, g_layout);
        bgfx::allocTransientIndexBuffer(&tib, idxCount, sizeof(ImDrawIdx) == 4);
        for (uint32_t i = 0; i < vtxCount; i++) {
            const ImDrawVert &v = list->VtxBuffer.Data[i];
            uint8_t *o = tvb.data + i * (uint32_t)tvb.stride;
            float *pos = (float *)o;
            pos[0] = v.pos.x;
            pos[1] = v.pos.y;
            pos[2] = 0.0f;
            float *uv = (float *)(o + 12);
            uv[0] = v.uv.x;
            uv[1] = v.uv.y;
            std::memcpy(o + 20, &v.col, sizeof(uint32_t));
        }
        std::memcpy(tib.data, list->IdxBuffer.Data, (size_t)idxCount * sizeof(ImDrawIdx));

        for (int cmd_i = 0; cmd_i < list->CmdBuffer.Size; cmd_i++) {
            const ImDrawCmd &cmd = list->CmdBuffer.Data[cmd_i];
            if (cmd.UserCallback != nullptr) {
                cmd.UserCallback(list, &cmd);
                continue;
            }
            float cx0 = (cmd.ClipRect.x - drawData->DisplayPos.x) * drawData->FramebufferScale.x;
            float cy0 = (cmd.ClipRect.y - drawData->DisplayPos.y) * drawData->FramebufferScale.y;
            float cx1 = (cmd.ClipRect.z - drawData->DisplayPos.x) * drawData->FramebufferScale.x;
            float cy1 = (cmd.ClipRect.w - drawData->DisplayPos.y) * drawData->FramebufferScale.y;
            if (cx1 <= cx0 || cy1 <= cy0) {
                continue;
            }
            uint16_t sx = clampU16(cx0, 0, vw);
            uint16_t sy = clampU16(cy0, 0, vh);
            uint16_t ex = clampU16(cx1, 0, vw);
            uint16_t ey = clampU16(cy1, 0, vh);
            if (ex <= sx || ey <= sy) {
                continue;
            }
            bgfx::setScissor(sx, sy, ex - sx, ey - sy);
            bgfx::setVertexBuffer(0, &tvb, cmd.VtxOffset, vtxCount - cmd.VtxOffset);
            bgfx::setIndexBuffer(&tib, cmd.IdxOffset, cmd.ElemCount);
            bool atlas = false;
            for (ImTextureID id : g_atlasIds) {
                if (id == cmd.GetTexID()) {
                    atlas = true;
                    break;
                }
            }
            uint32_t sampler = atlas
                ? (BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT
                      | BGFX_SAMPLER_MIP_POINT)
                : (BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP | BGFX_SAMPLER_MIN_ANISOTROPIC
                      | BGFX_SAMPLER_MAG_ANISOTROPIC | BGFX_SAMPLER_MIP_POINT);
            bgfx::setTexture(0, g_texFont, toBgfxTexture(cmd.GetTexID()), sampler);
            bool additive =
                g_whiteTexId != ImTextureID_Invalid && cmd.GetTexID() == g_whiteTexId;
            bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
                | (additive
                          ? BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE)
                          : BGFX_STATE_BLEND_ALPHA));
            bgfx::setTransform(modelPtr);
            bgfx::submit(view, g_program);
        }
    }
}

ImTextureID imguiTextureId(bgfx::TextureHandle handle) {
    return (ImTextureID)(uintptr_t)handle.idx;
}

ImFont *imguiMonoFont() {
    ImGui::SetCurrentContext(g_ctx);
    return g_monoFont;
}

ImFont *imguiSansFont() {
    ImGui::SetCurrentContext(g_ctx);
    return g_sansFont;
}

// Copyright (c) Charles J. Cliffe
// SPDX-License-Identifier: GPL-2.0+

#include "ui/imgui/AboutDialogState.h"
#include "ui/imgui/BgfxBackend.h"
#include "ui/imgui/cubicsdr_icon_png.h"
#include "ui/imgui/imgui_bgfx.h"

#include <imgui.h>

#include <vector>

#include "lodepng.h"

#include "CubicSDR.h"
#include "CubicSDRDefs.h"

namespace {

const char *kDevelopers[][3] = {
    {"Charles J. Cliffe", "@cjcliffe", "@ccliffe"},
    {"Vincent Sonnier", "@vsonnier", "@VincentSonnier"},
};

const char *kContributors[][2] = {
    {"Corne Lukken", "@Dantali0n"},
    {"Stanis\xc5\x82"
     "aw Pitucha",
        "@viraptor"},
    {"Tom Swartz", "@tomswartz07"},
    {"\xc8\x98tefan Talpalaru", "@stefantalpalaru"},
    {"Dell-Ray Sackett", "@lospheris"},
    {"Jiang Wei", "@jocover"},
    {"Infinity Cyberworks", "@infinitycyberworks"},
    {"Chris Motch", "@bodrick"},
    {"Antihax", "@antihax"},
    {"Rainbow", "@ra1nb0w"},
    {"Mariusz Ryndzionek", "@mryndzionek"},
    {"drahosj", "@drahosj"},
    {"Beno\xc3\xaet Allard", "@benallard"},
    {"Diane Bruce", "@DianeBruce"},
    {"Paul Colby", "@colbyAtCRI"},
    {"classabbyamp", "@classabbyamp"},
    {"SDRplay", "@SDRplay"},
    {"dforsi", "@dforsi"},
    {"Aleksey Makarenko", "@Magalex2x14"},
    {"James Watson", "@jawatson"},
    {"f4grx", "@f4grx"},
};

const char *kDonors[] = {
    "SDRplay / sdrplay.com",
    "Michael Ladd",
    "Automotive Templates",
    "Jorge Morales",
    "Michael Rooke",
    "Erik Mikkel Wied",
    "Christopher Esser",
    "TNCOM",
    "Alexander Sadleir",
    "Robert Duering",
    "Jim Deitch",
    "NooElec Inc. / nooelec.com",
    "David Ahlgren",
    "Ronald Cook",
    "Eric Peterson",
    "Geo Distributing",
    "James Carson",
    "Craig Williams",
    "Rudolf Schaffer",
    "John Katon",
    "Vincent Sonnier",
    "corq's auctions/L. Easterly LTD (x 5)",
    "Ivan Alekseev",
    "Ole-J\xc3\xb8rgen N\xc3\xa6ss Kolsrud",
    "Henrik Jagemyr",
    "Peter Haines",
    "Leon Abrassart",
    "George Alan Talbot",
    "Francisco Borja Marcos de la Puerta",
    "Ronald A. Lundeen",
    "Walter Horbert",
    "William Lloyd-Davies",
    "Bratislav Arandjelovic",
    "Gary Martin",
    "Einars Repse",
    "Timothy Gatton",
    "Stephen Cuccio",
    "Keshavlal Patel",
    "Bob Schatzman",
    "Robert Ross",
    "Roberto Bellotti",
    "Serge Van der Torre",
    "Dieter Schneider",
    "Petrika Janeku",
    "Chad Myslinsky",
    "Charlie Bruckner",
    "Jordan Parker",
    "Robert Chave Applied Physics Inc",
    "Marvin Calvert",
    "Chris Stone",
    "Erfurter Feurblume",
    "Makarenko Aleksey",
    "Anthony Lambiris",
    "Joe Burtinsky",
    "Dale Puckett",
    "Patrick Preitner",
    "William Soley",
    "Philipp Rudin",
    "Terrance Williams",
    "Charles Smith",
    "Ian Brooks",
    "J\xc3\xb6rg Behrens",
    "Daniel Garley",
    "David Witten",
    "Martin Landa",
    "Jos Stark",
    "Geoffroy Koechlin",
    "Michal Pas",
    "Will Entriken",
    "Manuel Verde Salmeron",
    "Juha-Pekka Hoglund",
    "Goetz Stroemsdoerfer",
    "John J Burgess Jr",
    "Arturo Caballero",
    "Ronald Tissier",
    "David Lawrence",
    "John Isella",
    "Chris Kurowicki",
    "William Collins",
    "Stefano Pasini",
    "Scott Forbes",
    "Rafael Mendez Trigueros",
    "Duane Damiano",
    "WhitakerAudio",
    "Alan at Radius LLC",
    "Melvin Charters",
    "Seth Fulton",
    "Boyd King",
    "Thomas Zicarelli",
    "Darrin Abend",
    "David Schulz",
    "Klaudius Godziek",
    "Donald Dryden",
    "SDC Sistemas de Control",
    "Vic Baker",
    "Luis Gimenez Carpena",
    "John Hutchins",
    "Chris Albone",
    "Henri David",
    "Koyo Masore",
    "Mark Jacob",
    "Luis Aynat",
    "Michael Carter",
    "Manuel Serrano C\xc3\xa1rdenas",
    "Vincent Portier",
    "Jean-Francois Laperriere",
};

const char *kThanksSoapy[] = {
    "Josh Blum / @guruofquality / pothosware.com",
};

const char *kThanksLiquid[] = {
    "Joseph D. Gaeddert / @jgaeddert / liquidsdr.com",
};

const char *kThanksIdeas[] = {
    "Ton Machielsen / @Toontje / @EA3HOE",
    "Mike Ladd / KD2KOG.com",
    "SDRplay team / @SDRplay / SDRplay.com",
    "SDRplay Facebook group",
    "Paul Warren / @pwarren",
    "Segesdi K\xc3\xa1roly / @jazzkutya",
    "Reddit RTL-SDR group /r/rtlsdr",
    "NooElec team / NooElec.com",
    "Everyone who's contributed to the GitHub issues; thanks!",
    "Please feel free to nominate anyone we might have missed.",
};

template <typename T, size_t N> constexpr size_t tableCount(const T (&)[N]) {
    return N;
}

bgfx::TextureHandle createIconTexture() {
    std::vector<unsigned char> rgba;
    unsigned w = 0;
    unsigned h = 0;
    if (lodepng::decode(rgba, w, h, s_cubicsdrIconPng, sizeof(s_cubicsdrIconPng)) != 0 || w == 0
        || h == 0) {
        return BGFX_INVALID_HANDLE;
    }
    unsigned sw = w / 4;
    unsigned sh = h / 4;
    if (sw < 1) {
        sw = 1;
    }
    if (sh < 1) {
        sh = 1;
    }
    std::vector<unsigned char> small(sw * sh * 4, 0);
    for (unsigned y = 0; y < sh; y++) {
        for (unsigned x = 0; x < sw; x++) {
            unsigned r = 0, g = 0, b = 0, a = 0, n = 0;
            for (unsigned yy = y * h / sh; yy < (y + 1) * h / sh; yy++) {
                for (unsigned xx = x * w / sw; xx < (x + 1) * w / sw; xx++) {
                    const unsigned char *px = &rgba[(yy * w + xx) * 4];
                    r += px[0];
                    g += px[1];
                    b += px[2];
                    a += px[3];
                    n++;
                }
            }
            unsigned char *out = &small[(y * sw + x) * 4];
            out[0] = (unsigned char)(r / n);
            out[1] = (unsigned char)(g / n);
            out[2] = (unsigned char)(b / n);
            out[3] = (unsigned char)(a / n);
        }
    }
    return bgfx::createTexture2D((uint16_t)sw, (uint16_t)sh, false, 1, bgfx::TextureFormat::RGBA8,
        0, bgfx::copy(small.data(), (uint32_t)small.size()));
}

void thanksSection(const char *title, const char *const *rows, size_t count) {
    ImGui::Separator();
    ImGui::TextDisabled("%s", title);
    for (size_t i = 0; i < count; i++) {
        ImGui::BulletText("%s", rows[i]);
    }
}

} // namespace

AboutState &aboutState() {
    static AboutState state;
    return state;
}

void openAboutDialog() {
    AboutState &as = aboutState();
    as.open = true;
    as.justOpened = true;
}

void closeAboutDialog() {
    aboutState().open = false;
}

void drawAboutOverlay(AboutState &as, float ww, float wh) {
    if (!as.open) {
        return;
    }
    float w = ww - 80.0f;
    if (w > 560.0f) {
        w = 560.0f;
    }
    if (w < 400.0f) {
        w = ww - 40.0f;
    }
    float h = wh - 80.0f;
    if (h > 480.0f) {
        h = 480.0f;
    }
    if (h < 300.0f) {
        h = wh - 40.0f;
    }
    ImGui::SetNextWindowSizeConstraints(ImVec2(420.0f, 320.0f), ImVec2(ww - 20.0f, wh - 20.0f));
    if (as.justOpened) {
        ImGui::SetNextWindowPos(ImVec2((ww - w) * 0.5f, (wh - h) * 0.5f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
        ImGui::SetNextWindowFocus();
        as.justOpened = false;
    }
    bool keepOpen = true;
    ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing;
    bool begun = ImGui::Begin("About", &keepOpen, flags);
    ImVec2 modalPos(0.0f, 0.0f);
    ImVec2 modalSize(0.0f, 0.0f);
    bool closeIt = false;
    if (begun) {
        modalPos = ImGui::GetWindowPos();
        modalSize = ImGui::GetWindowSize();
        if (!as.iconAttempted && bgfxBackendIsReady()) {
            as.iconAttempted = true;
            as.iconTex = createIconTexture();
        }
        ImGui::PushFont(imguiMonoFont(), 20.0f);
        if (bgfx::isValid(as.iconTex)) {
            float iconPx = 26.0f;
            ImGui::Image(imguiTextureId(as.iconTex), ImVec2(iconPx, iconPx));
            ImGui::SameLine();
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (iconPx - 20.0f) * 0.5f);
        }
        ImGui::TextUnformatted(CUBICSDR_INSTALL_NAME " v" CUBICSDR_VERSION);
        ImGui::PopFont();
        ImGui::Separator();
        if (ImGui::BeginTabBar("##abouttabs")) {
            ImGui::PushFont(imguiMonoFont(), 13.0f);
            if (ImGui::BeginTabItem("Developers")) {
                ImGui::BeginChild("##aboutdev", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
                if (ImGui::BeginTable("##devtable", 3, ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("##n", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("##g", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("##t", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted("Developed By");
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("GitHub");
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("Twitter");
                    for (size_t i = 0; i < tableCount(kDevelopers); i++) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(kDevelopers[i][0]);
                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("%s", kDevelopers[i][1]);
                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("%s", kDevelopers[i][2]);
                    }
                }
                ImGui::EndTable();
                ImGui::Separator();
                if (ImGui::BeginTable("##contribtable", 2, ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("##n", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableSetupColumn("##g", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted("Contributors");
                    ImGui::TableNextColumn();
                    ImGui::TextDisabled("GitHub");
                    for (size_t i = 0; i < tableCount(kContributors); i++) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextUnformatted(kContributors[i][0]);
                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("%s", kContributors[i][1]);
                    }
                }
                ImGui::EndTable();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Donations")) {
                ImGui::BeginChild("##aboutdon", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
                ImGui::TextWrapped("Thanks to everyone who donated at cubicsdr.com!");
                ImGui::Separator();
                for (size_t i = 0; i < tableCount(kDonors); i++) {
                    ImGui::BulletText("%s", kDonors[i]);
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Special Thanks")) {
                ImGui::BeginChild("##aboutthanks", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
                ImGui::TextUnformatted("Special Thanks To");
                thanksSection("SoapySDR Development and Assistance:", kThanksSoapy,
                    tableCount(kThanksSoapy));
                thanksSection("Liquid-DSP Development and Assistance:", kThanksLiquid,
                    tableCount(kThanksLiquid));
                thanksSection("Ideas, Direction & Encouragement:", kThanksIdeas,
                    tableCount(kThanksIdeas));
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::PopFont();
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
    if (!keepOpen) {
        closeIt = true;
    } else if (begun && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        closeIt = true;
    } else if (begun && ImGui::IsMouseClicked(ImGuiMouseButton_Left, false)) {
        ImVec2 mp = ImGui::GetIO().MousePos;
        if (mp.x < modalPos.x || mp.y < modalPos.y || mp.x >= modalPos.x + modalSize.x
            || mp.y >= modalPos.y + modalSize.y) {
            closeIt = true;
        }
    }
    if (closeIt) {
        closeAboutDialog();
    }
}

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_process.h>

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include "game/enhanced_config.h"
#include "game/highres_config.h"

namespace fs = std::filesystem;

namespace {

constexpr int kWindowWidth = 840;
constexpr int kWindowHeight = 800;

bool parse_boolean(const std::string& value, bool& result)
{
    if (value == "1" || SDL_strcasecmp(value.c_str(), "true") == 0 || SDL_strcasecmp(value.c_str(), "yes") == 0) {
        result = true;
        return true;
    }
    if (value == "0" || SDL_strcasecmp(value.c_str(), "false") == 0 || SDL_strcasecmp(value.c_str(), "no") == 0) {
        result = false;
        return true;
    }
    return false;
}

bool set_option(EnhancedConfig& config, const std::string& assignment, std::string& error)
{
    const auto separator = assignment.find('=');
    if (separator == std::string::npos) {
        error = "Expected key=value: " + assignment;
        return false;
    }
    const std::string key = assignment.substr(0, separator);
    const std::string value = assignment.substr(separator + 1);
    bool boolean_value = false;
    int integer_value = 0;

    try {
        if (SDL_strcasecmp(key.c_str(), "Width") == 0) {
            integer_value = std::stoi(value);
            if (integer_value < 800) throw std::invalid_argument("width");
            config.width = integer_value;
        } else if (SDL_strcasecmp(key.c_str(), "Height") == 0) {
            integer_value = std::stoi(value);
            if (integer_value < 600) throw std::invalid_argument("height");
            config.height = integer_value;
        } else if (SDL_strcasecmp(key.c_str(), "ScrollFPS") == 0) {
            integer_value = std::stoi(value);
            if (integer_value <= 0) throw std::invalid_argument("scroll fps");
            config.scroll_fps = integer_value;
        } else if (SDL_strcasecmp(key.c_str(), "ScrollDist") == 0) {
            integer_value = std::stoi(value);
            if (integer_value < 0) throw std::invalid_argument("scroll distance");
            config.scroll_dist = integer_value;
        } else if (SDL_strcasecmp(key.c_str(), "Language") == 0) {
            if (value != "auto" && value != "en" && value != "ru") {
                throw std::invalid_argument("language");
            }
            config.language = value;
        } else {
            bool* target = nullptr;
            if (SDL_strcasecmp(key.c_str(), "Windowed") == 0)
                target = &config.windowed;
            else if (SDL_strcasecmp(key.c_str(), "NoSound") == 0)
                target = &config.no_sound;
            else if (SDL_strcasecmp(key.c_str(), "KeepMapCache") == 0)
                target = &config.keep_map_cache;
            else if (SDL_strcasecmp(key.c_str(), "ExperienceOnKill") == 0)
                target = &config.experience_on_kill;
            else if (SDL_strcasecmp(key.c_str(), "IgnoreAptitudeToHit") == 0)
                target = &config.ignore_aptitude_to_hit;
            else if (SDL_strcasecmp(key.c_str(), "MVERebalance") == 0)
                target = &config.mve_rebalance;
            else if (SDL_strcasecmp(key.c_str(), "GrenadeRebalance") == 0)
                target = &config.grenade_rebalance;
            else if (SDL_strcasecmp(key.c_str(), "TechItems") == 0)
                target = &config.tech_items;
            else if (SDL_strcasecmp(key.c_str(), "Logos") == 0)
                target = &config.logos;
            else if (SDL_strcasecmp(key.c_str(), "Intro") == 0)
                target = &config.intro;
            if (target == nullptr || !parse_boolean(value, boolean_value)) {
                throw std::invalid_argument("boolean or key");
            }
            *target = boolean_value;
        }
    } catch (const std::exception&) {
        error = "Invalid setting: " + assignment;
        return false;
    }
    return true;
}

class Launcher {
public:
    Launcher(fs::path root, EnhancedConfig config)
        : game_root(std::move(root))
        , config(std::move(config))
    {
        mve = fs::exists(game_root / "ArcanumA_Language.dat");
        status = "Выберите модули и настройки, затем сохраните или запустите игру.";
    }

    bool validate()
    {
        if (!fs::is_regular_file(game_root / "tig.dat")) {
            status = "В выбранном каталоге не найден tig.dat.";
            return false;
        }

        const auto executable = game_executable();
        if (executable.empty()) {
            status = "В выбранном каталоге не найден arcanum-ce.";
            return false;
        }

        int display_width = 0;
        int display_height = 0;
        if (!display_size(display_width, display_height)) {
            status = "Не удалось определить разрешение экрана: " + std::string(SDL_GetError());
            return false;
        }
        if (config.width > display_width || config.height > display_height) {
            status = "Разрешение " + std::to_string(config.width) + " × " + std::to_string(config.height)
                + " превышает разрешение экрана " + std::to_string(display_width) + " × " + std::to_string(display_height) + ".";
            return false;
        }

        if (config.language == "en" && mve) {
            if (!fs::is_regular_file(game_root / "Mods" / "Languages" / "mve-en.dat")) {
                status = "Не найден Mods/Languages/mve-en.dat.";
                return false;
            }
        } else if (config.language == "ru" && !mve) {
            if (!fs::is_regular_file(game_root / "Mods" / "Languages" / "mve-ru-gog.dat")) {
                status = "Не найден Mods/Languages/mve-ru-gog.dat.";
                return false;
            }
        }

        const int mask = module_mask();
        if (mask != 0) {
            const auto path = mod_package_path(mask);
            if (!fs::is_regular_file(path)) {
                status = "Не найден пакет: " + path.lexically_relative(game_root).generic_string();
                return false;
            }
        }
        return true;
    }

    bool save()
    {
        if (!validate()) {
            return false;
        }
        std::string error;
        if (!enhanced_config_save(game_root / "arcanum-enhanced.ini", config, &error)) {
            status = error;
            return false;
        }
        status = "Сохранено: arcanum-enhanced.ini";
        return true;
    }

    int run()
    {
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
            std::cerr << "SDL_Init: " << SDL_GetError() << '\n';
            return 1;
        }

        window = SDL_CreateWindow(
            "Arcanum CE Enhanced",
            kWindowWidth,
            kWindowHeight,
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (window == nullptr) {
            std::cerr << "SDL_CreateWindow: " << SDL_GetError() << '\n';
            SDL_Quit();
            return 1;
        }
        SDL_SetWindowMinimumSize(window, 680, 560);

        renderer = SDL_CreateRenderer(window, nullptr);
        if (renderer == nullptr) {
            std::cerr << "SDL_CreateRenderer: " << SDL_GetError() << '\n';
            SDL_DestroyWindow(window);
            SDL_Quit();
            return 1;
        }

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;

        display_scale = SDL_GetWindowDisplayScale(window);
        if (display_scale <= 0.0f) {
            display_scale = 1.0f;
        }
        apply_system_theme();

        if (!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer)) {
            std::cerr << "Cannot initialize the Dear ImGui SDL3 backend.\n";
            ImGui::DestroyContext();
            SDL_DestroyRenderer(renderer);
            SDL_DestroyWindow(window);
            SDL_Quit();
            return 1;
        }
        if (!ImGui_ImplSDLRenderer3_Init(renderer)) {
            std::cerr << "Cannot initialize the Dear ImGui renderer backend.\n";
            ImGui_ImplSDL3_Shutdown();
            ImGui::DestroyContext();
            SDL_DestroyRenderer(renderer);
            SDL_DestroyWindow(window);
            SDL_Quit();
            return 1;
        }
        if (!load_fonts()) {
            std::cerr << "Cannot load a Unicode font with Cyrillic support.\n";
            ImGui_ImplSDLRenderer3_Shutdown();
            ImGui_ImplSDL3_Shutdown();
            ImGui::DestroyContext();
            SDL_DestroyRenderer(renderer);
            SDL_DestroyWindow(window);
            SDL_Quit();
            return 1;
        }

        while (running) {
            process_events();
            if (running) {
                render();
            }
            SDL_Delay(16);
        }

        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 0;
    }

    const std::string& status_message() const
    {
        return status;
    }

    void print() const
    {
        std::cout << "GameRoot=" << game_root.string() << '\n'
                  << "Width=" << config.width << '\n'
                  << "Height=" << config.height << '\n'
                  << "Windowed=" << config.windowed << '\n'
                  << "NoSound=" << config.no_sound << '\n'
                  << "KeepMapCache=" << config.keep_map_cache << '\n'
                  << "ExperienceOnKill=" << config.experience_on_kill << '\n'
                  << "IgnoreAptitudeToHit=" << config.ignore_aptitude_to_hit << '\n'
                  << "MVERebalance=" << config.mve_rebalance << '\n'
                  << "GrenadeRebalance=" << config.grenade_rebalance << '\n'
                  << "TechItems=" << config.tech_items << '\n'
                  << "Language=" << config.language << '\n'
                  << "ScrollFPS=" << config.scroll_fps << '\n'
                  << "ScrollDist=" << config.scroll_dist << '\n'
                  << "Logos=" << config.logos << '\n'
                  << "Intro=" << config.intro << '\n'
                  << "ModuleMask=" << module_mask() << '\n';
    }

private:
    fs::path game_root;
    EnhancedConfig config;
    bool mve = false;
    bool running = true;
    std::string status;
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    ImFont* regular_font = nullptr;
    ImFont* title_font = nullptr;
    float display_scale = 1.0f;
    ImVec4 accent_color { 0.80f, 0.55f, 0.20f, 1.0f };
    ImVec4 accent_hover_color { 0.88f, 0.63f, 0.28f, 1.0f };
    ImVec4 accent_active_color { 0.72f, 0.47f, 0.12f, 1.0f };

    int module_mask() const
    {
        return (config.mve_rebalance ? 1 : 0)
            | (config.grenade_rebalance ? 2 : 0)
            | (config.tech_items ? 4 : 0);
    }

    fs::path game_executable() const
    {
        for (const char* name : { "arcanum-ce", "arcanum-ce.exe" }) {
            const auto path = game_root / name;
            if (fs::is_regular_file(path)) {
                return path;
            }
        }
        return { };
    }

    fs::path mod_package_path(int mask) const
    {
        const std::string base = mve ? "mve" : "gog";
        const std::string language = config.language == "auto"
            ? (mve ? "ru" : "en")
            : config.language;
        return game_root / "Mods" / (base + "-" + language) / ("mods-" + std::to_string(mask) + ".dat");
    }

    bool display_size(int& width, int& height) const
    {
        SDL_DisplayID display = 0;
        if (window != nullptr) {
            display = SDL_GetDisplayForWindow(window);
        }
        if (display == 0) {
            display = SDL_GetPrimaryDisplay();
        }
        if (display == 0) {
            return false;
        }

        const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(display);
        if (mode == nullptr) {
            return false;
        }
        width = mode->w;
        height = mode->h;
        return true;
    }

    fs::path find_font() const
    {
        std::vector<fs::path> candidates = {
            game_root / "Mods" / "Fonts" / "DejaVuSans.ttf",
            game_root / "Mods" / "Fonts" / "NotoSans-Regular.ttf",
            "/usr/share/fonts/TTF/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/System/Library/Fonts/Supplemental/Arial.ttf",
        };
        if (const char* windir = std::getenv("WINDIR")) {
            candidates.emplace_back(fs::path(windir) / "Fonts" / "segoeui.ttf");
            candidates.emplace_back(fs::path(windir) / "Fonts" / "arial.ttf");
        }
        for (const auto& path : candidates) {
            if (fs::is_regular_file(path)) {
                return path;
            }
        }
        return { };
    }

    bool load_fonts()
    {
        const fs::path font_path = find_font();
        if (font_path.empty()) {
            return false;
        }

        ImGuiIO& io = ImGui::GetIO();
        const ImWchar* glyph_ranges = io.Fonts->GetGlyphRangesCyrillic();
        regular_font = io.Fonts->AddFontFromFileTTF(
            font_path.string().c_str(), 18.0f * display_scale, nullptr, glyph_ranges);
        title_font = io.Fonts->AddFontFromFileTTF(
            font_path.string().c_str(), 28.0f * display_scale, nullptr, glyph_ranges);
        if (regular_font == nullptr || title_font == nullptr) {
            return false;
        }
        io.FontDefault = regular_font;
        return true;
    }

    void apply_system_theme()
    {
        const bool light = SDL_GetSystemTheme() == SDL_SYSTEM_THEME_LIGHT;
        ImGui::GetStyle() = ImGuiStyle();
        if (light) {
            ImGui::StyleColorsLight();
        } else {
            ImGui::StyleColorsDark();
        }

        ImGuiStyle& style = ImGui::GetStyle();
        style.WindowPadding = ImVec2(24.0f, 20.0f);
        style.WindowBorderSize = 0.0f;
        style.ChildBorderSize = 0.0f;
        style.FrameBorderSize = 0.0f;
        style.WindowRounding = 0.0f;
        style.ChildRounding = 8.0f;
        style.FrameRounding = 6.0f;
        style.PopupRounding = 6.0f;
        style.GrabRounding = 6.0f;
        style.ScrollbarRounding = 6.0f;
        style.FramePadding = ImVec2(10.0f, 7.0f);
        style.ItemSpacing = ImVec2(10.0f, 9.0f);
        style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
        style.IndentSpacing = 16.0f;
        style.ScrollbarSize = 14.0f;

        accent_color = light
            ? ImVec4(0.68f, 0.40f, 0.10f, 1.0f)
            : ImVec4(0.88f, 0.64f, 0.28f, 1.0f);
        accent_hover_color = ImVec4(
            std::min(accent_color.x + 0.08f, 1.0f),
            std::min(accent_color.y + 0.08f, 1.0f),
            std::min(accent_color.z + 0.08f, 1.0f),
            1.0f);
        accent_active_color = ImVec4(
            accent_color.x * 0.85f,
            accent_color.y * 0.85f,
            accent_color.z * 0.85f,
            1.0f);

        auto& colors = style.Colors;
        colors[ImGuiCol_WindowBg] = light
            ? ImVec4(0.96f, 0.955f, 0.94f, 1.0f)
            : ImVec4(0.075f, 0.085f, 0.10f, 1.0f);
        colors[ImGuiCol_CheckMark] = accent_color;
        colors[ImGuiCol_Header] = light
            ? ImVec4(0.78f, 0.61f, 0.34f, 0.40f)
            : ImVec4(0.45f, 0.32f, 0.14f, 0.65f);
        colors[ImGuiCol_HeaderHovered] = accent_hover_color;
        colors[ImGuiCol_HeaderActive] = accent_active_color;
        colors[ImGuiCol_TextSelectedBg] = colors[ImGuiCol_Header];
        colors[ImGuiCol_SeparatorHovered] = accent_hover_color;
        colors[ImGuiCol_SeparatorActive] = accent_active_color;
        style.ScaleAllSizes(display_scale);
    }

    void section_header(const char* label) const
    {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, accent_color);
        ImGui::SeparatorText(label);
        ImGui::PopStyleColor();
    }

    void draw_resolution_combo()
    {
        const std::string current_label = std::to_string(config.width) + " × " + std::to_string(config.height);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (!ImGui::BeginCombo("##Resolution", current_label.c_str())) {
            return;
        }

        int display_width = 0;
        int display_height = 0;
        if (!display_size(display_width, display_height)) {
            status = "Не удалось определить разрешение экрана: " + std::string(SDL_GetError());
            ImGui::EndCombo();
            return;
        }

        std::vector<std::pair<int, int>> resolutions = {
            { 800, 600 },
            { 1024, 768 },
            { 1280, 720 },
            { 1280, 800 },
            { 1366, 768 },
            { 1600, 900 },
            { 1920, 1080 },
            { 2560, 1440 },
            { 3440, 1440 },
            { 3840, 2160 },
        };
        const std::pair<int, int> current = { config.width, config.height };
        if (std::find(resolutions.begin(), resolutions.end(), current) == resolutions.end()) {
            resolutions.push_back(current);
        }

        for (const auto& resolution : resolutions) {
            if (resolution.first > display_width || resolution.second > display_height) {
                continue;
            }
            const std::string label = std::to_string(resolution.first) + " × " + std::to_string(resolution.second);
            const bool selected = resolution == current;
            if (ImGui::Selectable(label.c_str(), selected)) {
                config.width = resolution.first;
                config.height = resolution.second;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }

    void draw_language_combo()
    {
        const char* current_label = "Авто";
        if (config.language == "en") {
            current_label = "English";
        } else if (config.language == "ru") {
            current_label = "Русский";
        }

        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (ImGui::BeginCombo("##Language", current_label)) {
            const std::pair<const char*, const char*> languages[] = {
                { "auto", "Авто" },
                { "en", "English" },
                { "ru", "Русский" },
            };
            for (const auto& language : languages) {
                const bool selected = config.language == language.first;
                if (ImGui::Selectable(language.second, selected)) {
                    config.language = language.first;
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
    }

    void draw_integer_combo(
        const char* id,
        int& value,
        std::initializer_list<int> options)
    {
        const std::string current_label = std::to_string(value);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (ImGui::BeginCombo(id, current_label.c_str())) {
            for (const int option : options) {
                const std::string option_label = std::to_string(option);
                const bool selected = value == option;
                if (ImGui::Selectable(option_label.c_str(), selected)) {
                    value = option;
                }
                if (selected) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }
    }

    void draw_ui()
    {
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin(
            "##ArcanumLauncher",
            nullptr,
            ImGuiWindowFlags_NoDecoration
                | ImGuiWindowFlags_NoMove
                | ImGuiWindowFlags_NoSavedSettings);

        ImGui::PushFont(title_font);
        ImGui::TextColored(accent_color, "Arcanum CE Enhanced");
        ImGui::PopFont();
        ImGui::TextDisabled("Настройка игры, совместимости и модулей");
        const std::string root = game_root.string();
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", root.c_str());
        ImGui::PopStyleColor();

        const float footer_height = 116.0f * display_scale;
        ImGui::BeginChild(
            "##Settings",
            ImVec2(0.0f, -footer_height),
            ImGuiChildFlags_None,
            ImGuiWindowFlags_NoSavedSettings);

        section_header("Экран и язык");
        if (ImGui::BeginTable("##DisplaySettings", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("Разрешение");
            ImGui::TableNextColumn();
            ImGui::Text("Язык");
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            draw_resolution_combo();
            ImGui::TableNextColumn();
            draw_language_combo();
            ImGui::EndTable();
        }

        section_header("Модули");
        ImGui::TextDisabled("Три независимых набора изменений");
        ImGui::Checkbox("MVE-Rebalance", &config.mve_rebalance);
        ImGui::Checkbox("Ребаланс гранат", &config.grenade_rebalance);
        ImGui::Checkbox("Новые предметы и схемы", &config.tech_items);

        section_header("Настройки игры");
        ImGui::Checkbox("Оконный режим", &config.windowed);
        ImGui::Checkbox("Без звука", &config.no_sound);
        ImGui::Checkbox("Сохранять кэш карт (MVE)", &config.keep_map_cache);
        ImGui::Checkbox("Опыт за убийство, а не за удары", &config.experience_on_kill);
        ImGui::Checkbox("Склонность не влияет на Точность", &config.ignore_aptitude_to_hit);
        ImGui::Checkbox("Показывать вступление", &config.intro);
        ImGui::Checkbox("Показывать логотипы", &config.logos);

        section_header("Прокрутка");
        if (ImGui::BeginTable("##ScrollSettings", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("Частота прокрутки");
            ImGui::TableNextColumn();
            ImGui::Text("Шаг прокрутки");
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            draw_integer_combo("##ScrollFPS", config.scroll_fps, { 20, 25, 30, 35, 40, 50, 60 });
            ImGui::TableNextColumn();
            draw_integer_combo("##ScrollDist", config.scroll_dist, { 0, 5, 10, 15, 20, 30, 40 });
            ImGui::EndTable();
        }
        ImGui::EndChild();

        ImGui::Spacing();
        ImGui::BeginChild(
            "##Status",
            ImVec2(0.0f, 46.0f * display_scale),
            ImGuiChildFlags_None,
            ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextWrapped("%s", status.c_str());
        ImGui::EndChild();

        const ImGuiStyle& style = ImGui::GetStyle();
        const float button_width = (ImGui::GetContentRegionAvail().x - 2.0f * style.ItemSpacing.x) / 3.0f;
        const ImVec2 button_size(button_width, 38.0f * display_scale);
        if (ImGui::Button("Сохранить", button_size)) {
            save();
        }
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, accent_color);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, accent_hover_color);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, accent_active_color);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.09f, 0.075f, 0.05f, 1.0f));
        if (ImGui::Button("Запустить", button_size)) {
            launch();
        }
        ImGui::PopStyleColor(4);
        ImGui::SameLine();
        if (ImGui::Button("Выход", button_size)) {
            running = false;
        }

        ImGui::End();
    }

    void launch()
    {
        if (!save()) {
            return;
        }
        const auto executable = game_executable();
        const std::string executable_string = executable.string();
        const std::string working_directory = game_root.string();
        const char* args[] = { executable_string.c_str(), nullptr };

        SDL_PropertiesID properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void*)args);
        SDL_SetStringProperty(properties, SDL_PROP_PROCESS_CREATE_WORKING_DIRECTORY_STRING, working_directory.c_str());
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
        SDL_Process* process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (process == nullptr) {
            status = std::string("Не удалось запустить игру: ") + SDL_GetError();
            return;
        }
        SDL_DestroyProcess(process);
        running = false;
    }

    void process_events()
    {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                running = false;
            } else if (event.type == SDL_EVENT_KEY_DOWN
                && event.key.key == SDLK_ESCAPE
                && !event.key.repeat) {
                running = false;
            } else if (event.type == SDL_EVENT_SYSTEM_THEME_CHANGED) {
                apply_system_theme();
            }
        }
    }

    void render()
    {
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        draw_ui();
        ImGui::Render();

        const ImVec4 clear_color = ImGui::GetStyle().Colors[ImGuiCol_WindowBg];
        SDL_SetRenderDrawColorFloat(
            renderer,
            clear_color.x,
            clear_color.y,
            clear_color.z,
            clear_color.w);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }
};

} // namespace

int main(int argc, char** argv)
{
    fs::path game_root = fs::current_path();
    std::vector<std::string> assignments;
    bool print_config = false;
    bool save_only = false;
    bool validate_only = false;

    for (int index = 1; index < argc; index++) {
        const std::string argument = argv[index];
        if (argument == "--game-root" && index + 1 < argc) {
            game_root = fs::absolute(argv[++index]);
        } else if (argument == "--set" && index + 1 < argc) {
            assignments.emplace_back(argv[++index]);
        } else if (argument == "--print-config") {
            print_config = true;
        } else if (argument == "--save-only") {
            save_only = true;
        } else if (argument == "--validate") {
            validate_only = true;
        } else if (argument == "--help") {
            std::cout << "Usage: arcanum-launcher [--game-root PATH] [--set key=value]... "
                         "[--print-config] [--validate] [--save-only]\n";
            return 0;
        } else {
            std::cerr << "Unknown or incomplete option: " << argument << '\n';
            return 2;
        }
    }

    std::error_code error;
    game_root = fs::weakly_canonical(game_root, error);
    if (error) {
        std::cerr << "Invalid game root: " << game_root << '\n';
        return 2;
    }
    fs::current_path(game_root, error);
    if (error) {
        std::cerr << "Cannot enter game root: " << game_root << '\n';
        return 2;
    }

    highres_config_load();
    enhanced_config_load();
    EnhancedConfig config = *enhanced_config_get();
    if (!config.loaded && fs::exists(game_root / "ArcanumA_Language.dat")) {
        config.keep_map_cache = true;
    }
    for (const auto& assignment : assignments) {
        std::string message;
        if (!set_option(config, assignment, message)) {
            std::cerr << message << '\n';
            return 2;
        }
    }

    const bool cli_action = print_config || save_only || validate_only;
    if ((save_only || validate_only) && !SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << "SDL_Init: " << SDL_GetError() << '\n';
        return 1;
    }

    Launcher launcher(game_root, config);
    if (print_config) {
        launcher.print();
    }

    int result = 0;
    if (save_only && !launcher.save()) {
        std::cerr << launcher.status_message() << '\n';
        result = 1;
    }
    if (result == 0 && validate_only && !launcher.validate()) {
        std::cerr << launcher.status_message() << '\n';
        result = 1;
    }
    if (cli_action) {
        if (save_only || validate_only) {
            SDL_Quit();
        }
        return result;
    }
    return launcher.run();
}

#include "game/enhanced_config.h"

#include <cstdlib>
#include <fstream>

#include <SDL3/SDL_stdinc.h>

#include "game/highres_config.h"

static EnhancedConfig enhanced_config;

static std::string trim(std::string value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return { };
    }
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

static bool parse_bool(const std::string& value, bool& result)
{
    if (SDL_strcasecmp(value.c_str(), "1") == 0
        || SDL_strcasecmp(value.c_str(), "true") == 0
        || SDL_strcasecmp(value.c_str(), "yes") == 0
        || SDL_strcasecmp(value.c_str(), "on") == 0) {
        result = true;
        return true;
    }
    if (SDL_strcasecmp(value.c_str(), "0") == 0
        || SDL_strcasecmp(value.c_str(), "false") == 0
        || SDL_strcasecmp(value.c_str(), "no") == 0
        || SDL_strcasecmp(value.c_str(), "off") == 0) {
        result = false;
        return true;
    }
    return false;
}

static bool parse_int(const std::string& value, int& result)
{
    if (value.empty()) {
        return false;
    }
    char* end = nullptr;
    long parsed = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str() || *end != '\0') {
        return false;
    }
    result = static_cast<int>(parsed);
    return true;
}

static void parse_line(const std::string& line)
{
    const auto separator = line.find('=');
    if (separator == std::string::npos) {
        return;
    }

    const std::string key = trim(line.substr(0, separator));
    const std::string value = trim(line.substr(separator + 1));
    bool boolean_value = false;
    int integer_value = 0;

    if (SDL_strcasecmp(key.c_str(), "Width") == 0) {
        if (parse_int(value, integer_value) && integer_value >= 800) {
            enhanced_config.width = integer_value;
        }
    } else if (SDL_strcasecmp(key.c_str(), "Height") == 0) {
        if (parse_int(value, integer_value) && integer_value >= 600) {
            enhanced_config.height = integer_value;
        }
    } else if (SDL_strcasecmp(key.c_str(), "Windowed") == 0) {
        if (parse_bool(value, boolean_value)) enhanced_config.windowed = boolean_value;
    } else if (SDL_strcasecmp(key.c_str(), "NoSound") == 0) {
        if (parse_bool(value, boolean_value)) enhanced_config.no_sound = boolean_value;
    } else if (SDL_strcasecmp(key.c_str(), "KeepMapCache") == 0) {
        if (parse_bool(value, boolean_value)) enhanced_config.keep_map_cache = boolean_value;
    } else if (SDL_strcasecmp(key.c_str(), "ExperienceOnKill") == 0) {
        if (parse_bool(value, boolean_value)) enhanced_config.experience_on_kill = boolean_value;
    } else if (SDL_strcasecmp(key.c_str(), "IgnoreAptitudeToHit") == 0) {
        if (parse_bool(value, boolean_value)) enhanced_config.ignore_aptitude_to_hit = boolean_value;
    } else if (SDL_strcasecmp(key.c_str(), "MVERebalance") == 0) {
        if (parse_bool(value, boolean_value)) enhanced_config.mve_rebalance = boolean_value;
    } else if (SDL_strcasecmp(key.c_str(), "GrenadeRebalance") == 0) {
        if (parse_bool(value, boolean_value)) enhanced_config.grenade_rebalance = boolean_value;
    } else if (SDL_strcasecmp(key.c_str(), "TechItems") == 0) {
        if (parse_bool(value, boolean_value)) enhanced_config.tech_items = boolean_value;
    } else if (SDL_strcasecmp(key.c_str(), "Language") == 0) {
        if (SDL_strcasecmp(value.c_str(), "auto") == 0
            || SDL_strcasecmp(value.c_str(), "en") == 0
            || SDL_strcasecmp(value.c_str(), "ru") == 0) {
            enhanced_config.language = value;
            for (char& ch : enhanced_config.language) {
                ch = static_cast<char>(SDL_tolower(static_cast<unsigned char>(ch)));
            }
        }
    } else if (SDL_strcasecmp(key.c_str(), "ScrollFPS") == 0) {
        if (parse_int(value, integer_value) && integer_value > 0) {
            enhanced_config.scroll_fps = integer_value;
        }
    } else if (SDL_strcasecmp(key.c_str(), "ScrollDist") == 0) {
        if (parse_int(value, integer_value) && integer_value >= 0) {
            enhanced_config.scroll_dist = integer_value;
        }
    } else if (SDL_strcasecmp(key.c_str(), "Logos") == 0) {
        if (parse_bool(value, boolean_value)) enhanced_config.logos = boolean_value;
    } else if (SDL_strcasecmp(key.c_str(), "Intro") == 0) {
        if (parse_bool(value, boolean_value)) enhanced_config.intro = boolean_value;
    }
}

void enhanced_config_load(void)
{
    const HighResConfig* highres = highres_config_get();
    enhanced_config = { };
    enhanced_config.width = highres->width > 0 ? highres->width : 800;
    enhanced_config.height = highres->height > 0 ? highres->height : 600;
    enhanced_config.windowed = highres->windowed;
    enhanced_config.experience_on_kill = true;
    enhanced_config.ignore_aptitude_to_hit = true;
    enhanced_config.scroll_fps = highres->scroll_fps > 0 ? highres->scroll_fps : 35;
    enhanced_config.scroll_dist = highres->scroll_dist >= 0 ? highres->scroll_dist : 10;
    enhanced_config.logos = highres->logos;
    enhanced_config.intro = highres->intro;
    enhanced_config.language = "auto";

    std::ifstream stream("arcanum-enhanced.ini", std::ios::binary);
    if (!stream) {
        return;
    }

    enhanced_config.loaded = true;
    std::string line;
    while (std::getline(stream, line)) {
        const auto comment = line.find("//");
        if (comment != std::string::npos) {
            line.resize(comment);
        }
        parse_line(line);
    }
}

const EnhancedConfig* enhanced_config_get(void)
{
    return &enhanced_config;
}

bool enhanced_config_save(const std::filesystem::path& path, const EnhancedConfig& config, std::string* error)
{
    if (config.width < 800 || config.height < 600 || config.scroll_fps <= 0 || config.scroll_dist < 0) {
        if (error != nullptr) {
            *error = "Invalid resolution or scrolling settings";
        }
        return false;
    }
    if (config.language != "auto" && config.language != "en" && config.language != "ru") {
        if (error != nullptr) {
            *error = "Unsupported language";
        }
        return false;
    }

    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        if (error != nullptr) {
            *error = "Cannot write " + path.string();
        }
        return false;
    }

    stream << "Version=1\n";
    stream << "Width=" << config.width << "\n";
    stream << "Height=" << config.height << "\n";
    stream << "Windowed=" << config.windowed << "\n";
    stream << "NoSound=" << config.no_sound << "\n";
    stream << "KeepMapCache=" << config.keep_map_cache << "\n";
    stream << "ExperienceOnKill=" << config.experience_on_kill << "\n";
    stream << "IgnoreAptitudeToHit=" << config.ignore_aptitude_to_hit << "\n";
    stream << "MVERebalance=" << config.mve_rebalance << "\n";
    stream << "GrenadeRebalance=" << config.grenade_rebalance << "\n";
    stream << "TechItems=" << config.tech_items << "\n";
    stream << "Language=" << config.language << "\n";
    stream << "ScrollFPS=" << config.scroll_fps << "\n";
    stream << "ScrollDist=" << config.scroll_dist << "\n";
    stream << "Logos=" << config.logos << "\n";
    stream << "Intro=" << config.intro << "\n";

    if (!stream) {
        if (error != nullptr) {
            *error = "Cannot write " + path.string();
        }
        return false;
    }
    return true;
}

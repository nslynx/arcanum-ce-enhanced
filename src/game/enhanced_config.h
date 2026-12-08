#ifndef ARCANUM_GAME_ENHANCED_CONFIG_H_
#define ARCANUM_GAME_ENHANCED_CONFIG_H_

#include <filesystem>
#include <string>

struct EnhancedConfig {
    bool loaded;
    int width;
    int height;
    bool windowed;
    bool no_sound;
    bool keep_map_cache;
    bool experience_on_kill;
    bool ignore_aptitude_to_hit;
    bool mve_rebalance;
    bool grenade_rebalance;
    bool tech_items;
    std::string language;
    int scroll_fps;
    int scroll_dist;
    bool logos;
    bool intro;
};

void enhanced_config_load(void);
const EnhancedConfig* enhanced_config_get(void);
bool enhanced_config_save(const std::filesystem::path& path, const EnhancedConfig& config, std::string* error = nullptr);

#endif /* ARCANUM_GAME_ENHANCED_CONFIG_H_ */

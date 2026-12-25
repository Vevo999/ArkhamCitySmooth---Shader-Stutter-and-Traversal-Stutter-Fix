#pragma once
#include <string>
#include <vector>

struct Override { std::string section, key, value; };

struct Config {
    bool dx11 = true, prefetch = true, memoryCache = true, gamepadFix = true;
    bool affinityFix = true, log = true, precompile = true, asyncPipelines = true, fastEvents = true, vsync = false, evenFrames = true, directMouse = true, codeStudy = false, ownCores = true, physxFix = true;
    unsigned prefetchMaxMB = 16000, memoryCacheMB = 128, fpsCap = 200, vrrMargin = 5, gcThreads = 4, loadSliceUs = 2000;
    std::vector<Override> overrides, inputOverrides;   // for the engine and the input ini
};

bool IEquals(const std::string& a, const std::string& b);
extern double g_fpsLimitSeen;   // MaxSmoothedFrameRate of the user ini

extern Config g_cfg;

Config ParseConfig(const std::string& text);

// Returns ini text with the overrides applied. With insertMissing, keys that
// are absent are added; otherwise only existing keys are replaced. With
// ownLimiter, the frame rate limiter of the game is turned off.
std::string PatchIni(const std::string& text, const std::vector<Override>& ov, bool insertMissing, bool ownLimiter);

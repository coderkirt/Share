#pragma once

#include "common.hpp"
#include "discovery.hpp"

#include <string>

struct AppConfig {
    unsigned short port = kDefaultPort;
    unsigned short discoveryPort = kDiscoveryPort;
    std::string outputDir = ".";
    std::string logFile = "wifi-share.log";
    bool autoAccept = false;
};

bool parseConfigLine(const std::string& line, std::string& keyOut, std::string& valueOut);
bool loadConfigFile(const std::string& path, AppConfig& configOut);

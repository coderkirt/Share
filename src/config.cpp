#include "config.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>

namespace {

std::string trim(const std::string& s) {
    std::size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    std::size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

}

bool parseConfigLine(const std::string& line, std::string& keyOut, std::string& valueOut) {
    std::string cleaned = trim(line);
    if (cleaned.empty() || cleaned[0] == '#' || cleaned[0] == ';') {
        return false;
    }

    std::size_t eq = cleaned.find('=');
    if (eq == std::string::npos) {
        return false;
    }

    keyOut = toLower(trim(cleaned.substr(0, eq)));
    valueOut = trim(cleaned.substr(eq + 1));
    return !keyOut.empty();
}

bool loadConfigFile(const std::string& path, AppConfig& configOut) {
    std::ifstream file(path);
    if (!file) {
        return false;
    }

    std::string line;
    while (std::getline(file, line)) {
        std::string key;
        std::string value;
        if (!parseConfigLine(line, key, value)) {
            continue;
        }

        if (key == "port") {
            try {
                int p = std::stoi(value);
                if (p > 0 && p <= 65535) {
                    configOut.port = static_cast<unsigned short>(p);
                }
            } catch (const std::exception&) {
                std::cerr << "Invalid port in config: " << value << '\n';
            }
        } else if (key == "discovery_port") {
            try {
                int p = std::stoi(value);
                if (p > 0 && p <= 65535) {
                    configOut.discoveryPort = static_cast<unsigned short>(p);
                }
            } catch (const std::exception&) {
                std::cerr << "Invalid discovery_port in config: " << value << '\n';
            }
        } else if (key == "output_dir") {
            if (!value.empty()) {
                configOut.outputDir = value;
            }
        } else if (key == "log_file") {
            if (!value.empty()) {
                configOut.logFile = value;
            }
        } else if (key == "auto_accept") {
            std::string lower = toLower(value);
            configOut.autoAccept = (lower == "true" || lower == "1" || lower == "yes");
        }
    }

    return true;
}

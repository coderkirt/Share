#pragma once

#include <fstream>
#include <string>

class Logger {
public:
    explicit Logger(const std::string& filePath = "");
    void open(const std::string& filePath);
    void info(const std::string& message);
    void error(const std::string& message);

private:
    void writeLine(const std::string& level, const std::string& message);
    std::ofstream file_;
};

#include "logger.hpp"

#include <windows.h>

#include <iomanip>
#include <sstream>

namespace {

std::string currentTimestamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);

    std::ostringstream oss;
    oss << std::setfill('0')
        << std::setw(4) << st.wYear << '-'
        << std::setw(2) << st.wMonth << '-'
        << std::setw(2) << st.wDay << ' '
        << std::setw(2) << st.wHour << ':'
        << std::setw(2) << st.wMinute << ':'
        << std::setw(2) << st.wSecond;
    return oss.str();
}

}

Logger::Logger(const std::string& filePath) {
    if (!filePath.empty()) {
        open(filePath);
    }
}

void Logger::open(const std::string& filePath) {
    if (file_.is_open()) {
        file_.close();
    }
    file_.open(filePath, std::ios::app);
}

void Logger::info(const std::string& message) {
    writeLine("INFO", message);
}

void Logger::error(const std::string& message) {
    writeLine("ERROR", message);
}

void Logger::writeLine(const std::string& level, const std::string& message) {
    if (!file_.is_open()) {
        return;
    }
    file_ << '[' << currentTimestamp() << "] [" << level << "] " << message << '\n';
    file_.flush();
}

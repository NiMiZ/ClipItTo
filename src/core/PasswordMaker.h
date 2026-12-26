#pragma once

#include <QString>

namespace clipitto::passwordmaker {

constexpr int kMinLength = 8;
constexpr int kMaxLength = 64;

// Lower and upper case letters are always in it.
struct Options {
    int length = 20;
    bool digits = true;
    bool symbols = true;
    bool lookAlikes = false; // I l 1 O 0, which are easy to mix up when a password is typed by hand
};

// A random password from the system's secure generator, with at least one character of every kind. The caller wipes it.
QString make(const Options& options);

} // namespace clipitto::passwordmaker

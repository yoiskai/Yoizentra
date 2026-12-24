#pragma once
#include <memory>

namespace ly::app {

class IntroSound {
public:
    static std::unique_ptr<IntroSound> load(double lead_ms);
    static std::unique_ptr<IntroSound> open();
    bool read(const wchar_t* resource);
    bool start(double from_ms);
    double position_ms() const;
    ~IntroSound();
    void play();
    void pause(bool p);
    void volume(float v);
    bool done() const;
    struct Impl;

private:
    IntroSound() = default;
    std::unique_ptr<Impl> d;
};

}

#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "gfx/image.h"

namespace ly::app {

class App;

class Planet {
public:
    struct Look {
        float lon = 0, lat = 0;
        float sun = 90, front = 0;
        float light = 1;
    };
    static std::shared_ptr<Planet> make(App& a);
    bool ready() const { return ready_; }

    static constexpr float REACH = 1.16f;
    gfx::Image::Ptr shot(gfx::RectF r, int w, int h, float radius, const Look& look) const;

private:
    struct Texel {
        uint8_t shade, city, sea, cloud;
        int8_t dx, dy, dz, pad;
    };
    static constexpr int S = 640;
    std::vector<Texel> face_[6];
    std::atomic<bool> ready_{false};
    void build();
};

bool earth_land(float lon, float lat);

}

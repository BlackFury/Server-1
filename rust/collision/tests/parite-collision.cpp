#include "RustCollision.h"
#include <cassert>
#include <cstdlib>
#include <cstdint>
#include <iostream>

template <class Real>
std::uint64_t compareRay(int startX, int startY, int endX, int endY, std::uint32_t mode)
{
    T4CRay ray;
    assert(t4c_ray_init(&ray, startX, startY, endX, endY, mode));
    const int dx = endX - startX;
    const int dy = endY - startY;
    const bool xMajor = std::abs(dx) >= std::abs(dy);
    const int major = xMajor ? dx : dy;
    const int minor = xMajor ? dy : dx;
    const int length = std::abs(major);
    const Real slope = length ? static_cast<Real>(minor) / static_cast<Real>(length) : Real(0);
    int x = 0, y = 0;
    for (int step = 1; step <= length; ++step)
    {
        const int majorDelta = (major > 0 ? 1 : -1) * step;
        const int oldX = xMajor ? startX + majorDelta : static_cast<int>(startX + slope * step);
        const int oldY = xMajor ? static_cast<int>(startY + slope * step) : startY + majorDelta;
        assert(t4c_ray_next(&ray, &x, &y));
        assert(x == oldX && y == oldY);
    }
    assert(!t4c_ray_next(&ray, &x, &y));
    return length;
}

int main()
{
    std::uint64_t tiles = 0;
    int rays = 0;
    for (int x : {0, 27, 2048, 32000})
    {
        for (int y : {0, 19, 4096, 32000})
        {
            for (int dx = -47; dx <= 47; ++dx)
            for (int dy = -47; dy <= 47; ++dy)
            {
                if (x + dx < 0 || y + dy < 0)
                    continue;
                tiles += compareRay<double>(x, y, x + dx, y + dy, T4C_COLLISION_RAY);
                tiles += compareRay<float>(x, y, x + dx, y + dy, T4C_ATTACK_RAY);
                rays += 2;
            }
        }
    }
    assert(!t4c_ray_init(nullptr, 1, 2, 3, 4, T4C_COLLISION_RAY));
    assert(!t4c_ray_next(nullptr, nullptr, nullptr));
    std::cout << rays << " trajectoires, " << tiles << " cases identiques entre C++ et Rust\n";
}

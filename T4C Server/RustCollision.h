#pragma once
#include <cstdint>

#ifdef _MSC_VER
#define T4C_RUST_CALL __cdecl
#else
#define T4C_RUST_CALL
#endif

struct T4CRay
{
    std::int32_t x, y, dx, dy;
    std::uint32_t step, mode;
};

enum : std::uint32_t { T4C_COLLISION_RAY = 0, T4C_ATTACK_RAY = 1 };

extern "C" std::uint8_t T4C_RUST_CALL t4c_ray_init(
    T4CRay*, std::int32_t, std::int32_t, std::int32_t, std::int32_t, std::uint32_t);
extern "C" std::uint8_t T4C_RUST_CALL t4c_ray_next(T4CRay*, std::int32_t*, std::int32_t*);

static_assert(sizeof(T4CRay) == 24 && alignof(T4CRay) == 4, "Unexpected Rust ray ABI");

#undef T4C_RUST_CALL

#pragma once
#include <array>
#include <cmath>

namespace scene {
using Vec3 = std::array<float, 3>;

inline Vec3 operator-(Vec3 a, Vec3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline float dot(Vec3 a, Vec3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
inline Vec3 normalized(Vec3 a) {
    const float length = std::sqrt(dot(a, a));
    return {a[0] / length, a[1] / length, a[2] / length};
}

// Column-major 4x4 matrix acting on column vectors: element (row, column) is m[column * 4 + row].
struct Mat4 {
    std::array<float, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    float& at(int row, int column) { return m[column * 4 + row]; }
    float at(int row, int column) const { return m[column * 4 + row]; }

    Vec3 transform_point(Vec3 p) const {
        return {at(0, 0) * p[0] + at(0, 1) * p[1] + at(0, 2) * p[2] + at(0, 3),
                at(1, 0) * p[0] + at(1, 1) * p[1] + at(1, 2) * p[2] + at(1, 3),
                at(2, 0) * p[0] + at(2, 1) * p[1] + at(2, 2) * p[2] + at(2, 3)};
    }
};

inline Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 result;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) sum += a.at(row, k) * b.at(k, column);
            result.at(row, column) = sum;
        }
    }
    return result;
}

// An axis-aligned box, empty until something is added.
struct Box {
    Vec3 low{1e30f, 1e30f, 1e30f}, high{-1e30f, -1e30f, -1e30f};

    bool empty() const { return low[0] > high[0]; }
    void add(Vec3 point) {
        for (int axis = 0; axis < 3; ++axis) {
            low[axis] = point[axis] < low[axis] ? point[axis] : low[axis];
            high[axis] = point[axis] > high[axis] ? point[axis] : high[axis];
        }
    }
    void merge(const Box& box) {
        if (box.empty()) return;
        add(box.low);
        add(box.high);
    }
};

// The box around a box's corners moved by a transform, which holds whatever the box held.
inline Box transformed(const Box& box, const Mat4& transform) {
    Box result;
    if (box.empty()) return result;
    for (int corner = 0; corner < 8; ++corner) {
        result.add(transform.transform_point({(corner & 1) ? box.high[0] : box.low[0], (corner & 2) ? box.high[1] : box.low[1], (corner & 4) ? box.high[2] : box.low[2]}));
    }
    return result;
}

// Right-handed view matrix. The camera looks along -Z in view space.
inline Mat4 look_at(Vec3 eye, Vec3 target, Vec3 up) {
    const Vec3 forward = normalized(target - eye);
    const Vec3 right = normalized(cross(forward, up));
    const Vec3 true_up = cross(right, forward);
    Mat4 view;
    for (int column = 0; column < 3; ++column) {
        view.at(0, column) = right[column];
        view.at(1, column) = true_up[column];
        view.at(2, column) = -forward[column];
    }
    view.at(0, 3) = -dot(right, eye);
    view.at(1, 3) = -dot(true_up, eye);
    view.at(2, 3) = dot(forward, eye);
    return view;
}

// Right-handed perspective projection to clip space with depth from 0 at near to 1 at far.
inline Mat4 perspective(float vertical_fov_radians, float aspect, float near_plane, float far_plane) {
    const float f = 1.0f / std::tan(vertical_fov_radians / 2);
    Mat4 projection;
    projection.m.fill(0);
    projection.at(0, 0) = f / aspect;
    projection.at(1, 1) = f;
    projection.at(2, 2) = far_plane / (near_plane - far_plane);
    projection.at(2, 3) = near_plane * far_plane / (near_plane - far_plane);
    projection.at(3, 2) = -1;
    return projection;
}
}

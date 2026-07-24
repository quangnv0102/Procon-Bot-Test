#pragma once

#include <array>
#include <cstdlib>
#include <vector>

// Toán học lưới lục giác kiểu "even-r" (hàng chẵn lệch phải), đúng như thể lệ
// HEXUDON mô tả: "bot tự tính hình học lục giác even-r (hàng chẵn lệch phải)".
// Bản đồ chỉ cấp width/height/cells (không có sẵn danh sách ô kề), nên các hàm
// dưới đây tính neighbor/distance từ toạ độ offset (col, row).
namespace hex {

struct Offset {
    int col;
    int row;
    bool operator==(const Offset& o) const { return col == o.col && row == o.row; }
};

struct Cube {
    int x, y, z;
};

// Đề bài đánh số ô 0..(width*height-1) theo hàng (row-major).
inline Offset indexToOffset(int index, int width) {
    return {index % width, index / width};
}

inline int offsetToIndex(const Offset& o, int width) {
    return o.row * width + o.col;
}

// Quy đổi even-r: hàng chẵn (row % 2 == 0) được coi là lệch phải nửa ô.
inline Cube offsetToCube(const Offset& o) {
    int x = o.col - (o.row + (o.row & 1)) / 2;
    int z = o.row;
    int y = -x - z;
    return {x, y, z};
}

inline Offset cubeToOffset(const Cube& c) {
    int col = c.x + (c.z + (c.z & 1)) / 2;
    int row = c.z;
    return {col, row};
}

inline int cubeDistance(const Cube& a, const Cube& b) {
    return (std::abs(a.x - b.x) + std::abs(a.y - b.y) + std::abs(a.z - b.z)) / 2;
}

inline int hexDistance(const Offset& a, const Offset& b) {
    return cubeDistance(offsetToCube(a), offsetToCube(b));
}

// 6 hướng cố định trong không gian cube — không phụ thuộc parity của hàng,
// đây là lý do dùng cube coordinates thay vì bảng offset chẵn/lẻ dễ nhầm lẫn.
inline constexpr std::array<Cube, 6> kCubeDirections = {{
    {+1, -1, 0}, {+1, 0, -1}, {0, +1, -1}, {-1, +1, 0}, {-1, 0, +1}, {0, -1, +1},
}};

inline bool inBounds(const Offset& o, int width, int height) {
    return o.col >= 0 && o.col < width && o.row >= 0 && o.row < height;
}

// Tối đa 6 ô kề hợp lệ (đã cắt theo biên bản đồ) của ô o.
inline std::vector<Offset> neighbors(const Offset& o, int width, int height) {
    std::vector<Offset> result;
    result.reserve(6);
    Cube c = offsetToCube(o);
    for (const auto& d : kCubeDirections) {
        Cube nc{c.x + d.x, c.y + d.y, c.z + d.z};
        Offset no = cubeToOffset(nc);
        if (inBounds(no, width, height)) {
            result.push_back(no);
        }
    }
    return result;
}

}  // namespace hex

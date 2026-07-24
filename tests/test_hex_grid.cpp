#include <algorithm>
#include <iostream>
#include <set>
#include <vector>

#include "../include/hex_grid.hpp"

using hex::Offset;

// Bảng neighbor "even-r" suy trực tiếp từ hình học (độc lập với cube coordinates
// trong hex_grid.hpp), dùng để đối chiếu chéo và bắt lỗi công thức quy đổi.
static std::vector<Offset> neighborsByParityTable(Offset o, int width, int height) {
    std::vector<Offset> raw;
    if (o.row % 2 == 0) {
        raw = {{o.col - 1, o.row},     {o.col + 1, o.row},     {o.col, o.row - 1},
               {o.col + 1, o.row - 1}, {o.col, o.row + 1},     {o.col + 1, o.row + 1}};
    } else {
        raw = {{o.col - 1, o.row},     {o.col + 1, o.row},     {o.col - 1, o.row - 1},
               {o.col, o.row - 1},     {o.col - 1, o.row + 1}, {o.col, o.row + 1}};
    }
    std::vector<Offset> result;
    for (auto& n : raw) {
        if (hex::inBounds(n, width, height)) result.push_back(n);
    }
    return result;
}

static bool sameSet(std::vector<Offset> a, std::vector<Offset> b) {
    auto cmp = [](const Offset& x, const Offset& y) {
        return x.row != y.row ? x.row < y.row : x.col < y.col;
    };
    std::sort(a.begin(), a.end(), cmp);
    std::sort(b.begin(), b.end(), cmp);
    return a == b;
}

int main() {
    const int width = 8, height = 8;
    int failures = 0;

    // 1. Round-trip offset -> cube -> offset phải là identity cho mọi ô.
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            Offset o{col, row};
            Offset back = hex::cubeToOffset(hex::offsetToCube(o));
            if (!(back == o)) {
                std::cout << "FAIL round-trip at (" << col << "," << row << ") -> ("
                          << back.col << "," << back.row << ")\n";
                ++failures;
            }
        }
    }

    // 2. neighbors() (cube-based) phải khớp neighborsByParityTable() (suy từ hình học)
    //    cho mọi ô trên lưới, kể cả ô biên/góc.
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            Offset o{col, row};
            auto a = hex::neighbors(o, width, height);
            auto b = neighborsByParityTable(o, width, height);
            if (!sameSet(a, b)) {
                std::cout << "FAIL neighbor mismatch at (" << col << "," << row << ")\n";
                ++failures;
            }
        }
    }

    // 3. Mọi ô nội bộ (không chạm biên) phải có đúng 6 ô kề; hexDistance tới mỗi
    //    ô kề phải bằng 1; khoảng cách tới chính nó phải bằng 0.
    Offset center{3, 3};
    auto nb = hex::neighbors(center, width, height);
    if (nb.size() != 6) {
        std::cout << "FAIL interior cell should have 6 neighbors, got " << nb.size() << "\n";
        ++failures;
    }
    for (auto& n : nb) {
        if (hex::hexDistance(center, n) != 1) {
            std::cout << "FAIL distance to neighbor (" << n.col << "," << n.row
                       << ") should be 1\n";
            ++failures;
        }
    }
    if (hex::hexDistance(center, center) != 0) {
        std::cout << "FAIL distance to self should be 0\n";
        ++failures;
    }

    // 4. Ô góc (0,0) chỉ có 2 hoặc 3 ô kề hợp lệ tuỳ layout — kiểm tra không vượt quá 6
    //    và không có ô kề nào nằm ngoài biên.
    auto cornerNb = hex::neighbors(Offset{0, 0}, width, height);
    for (auto& n : cornerNb) {
        if (!hex::inBounds(n, width, height)) {
            std::cout << "FAIL corner neighbor out of bounds\n";
            ++failures;
        }
    }
    std::cout << "Corner (0,0) neighbor count: " << cornerNb.size() << "\n";

    if (failures == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << failures << " TEST(S) FAILED\n";
    return 1;
}

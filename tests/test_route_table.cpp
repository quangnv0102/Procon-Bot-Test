// Kiểm chứng RouteTable (bảng tra Pareto ngược) — thứ thay cho ParetoRouter.
//
// Hai loại kiểm tra, cả hai đều BẮT BUỘC:
//  (A) TỰ NHẤT QUÁN: mọi đường trả về phải hợp lệ thật — ô kề nhau, không vào
//      ao, tổng bước khớp `steps`, nhiên liệu không bao giờ âm và khớp
//      `endFuel`. Đây là thứ chặn được lớp bug nguy hiểm nhất (dựng lại đường
//      sai do index nhãn lệch).
//  (B) ĐỐI CHIẾU vét cạn: trên lưới nhỏ, so số bước ít nhất mà bảng tìm được
//      với Dijkstra vét cạn trên trạng thái (ô, xăng) — phải BẰNG NHAU, vì
//      bảng là chính xác chứ không xấp xỉ.
#include <iostream>
#include <queue>
#include <random>
#include <string>
#include <vector>

#include "../include/route_table.hpp"

using namespace hexplanner;

static int failures = 0;

static void expect(bool cond, const std::string& msg) {
    if (!cond) {
        std::cout << "FAIL: " << msg << "\n";
        ++failures;
    }
}

// Bản đồ ngẫu nhiên có đủ 4 loại địa hình (ao đủ nhiều để đường đi phải vòng).
static hexsim::Match makeMatch(int w, int h, int fuelCap, unsigned seed) {
    hexsim::Match m;
    m.grid.width = w;
    m.grid.height = h;
    m.grid.cells.resize(static_cast<size_t>(w) * h);
    std::mt19937 rng(seed);
    for (auto& c : m.grid.cells) {
        int r = static_cast<int>(rng() % 100);
        if (r < 55) c = {hexpath::Terrain::Plains, {}};
        else if (r < 70) c = {hexpath::Terrain::Mountain, {}};
        else if (r < 82) c = {hexpath::Terrain::Pond, {}};
        else if (r < 90) c = {hexpath::Terrain::Road, hexpath::RoadState::Clear};
        else if (r < 95) c = {hexpath::Terrain::Road, hexpath::RoadState::Busy};
        else c = {hexpath::Terrain::Road, hexpath::RoadState::Jammed};
    }
    m.fuelCapacity = fuelCap;
    return m;
}

// Dijkstra VÉT CẠN trên (ô, xăng) — chậm nhưng chắc chắn đúng; dùng làm chuẩn.
// Trả về số bước ít nhất từ (start, fuel) tới target, hoặc -1 nếu không tới nổi.
static int bruteForceMinSteps(const hexsim::Match& m, int start, int fuel, int target,
                              int maxSteps) {
    const auto& g = m.grid;
    const int n = g.width * g.height;
    const int cap = m.fuelCapacity;
    const int states = cap + 1;
    std::vector<int> dist(static_cast<size_t>(n) * states, -1);
    auto idx = [&](int c, int f) { return c * states + f; };
    std::priority_queue<std::pair<int, int>, std::vector<std::pair<int, int>>,
                        std::greater<>> pq;
    int f0 = std::min(fuel, cap);
    dist[idx(start, f0)] = 0;
    pq.push({0, idx(start, f0)});
    int best = -1;
    while (!pq.empty()) {
        auto [d, s] = pq.top();
        pq.pop();
        if (dist[s] != d) continue;
        int cell = s / states, f = s % states;
        if (cell == target && d > 0) {
            best = d;
            break;
        }
        hexpath::MoveCost mc = hexpath::moveCostOf(g.cells[cell]);
        if (!mc.passable || f < mc.fuel || d + mc.steps > maxSteps) continue;
        for (const auto& o : hex::neighbors(hex::indexToOffset(cell, g.width), g.width, g.height)) {
            int v = hex::offsetToIndex(o, g.width);
            if (!hexpath::moveCostOf(g.cells[v]).passable) continue;
            int nf = f - mc.fuel, nd = d + mc.steps;
            if (dist[idx(v, nf)] < 0 || nd < dist[idx(v, nf)]) {
                dist[idx(v, nf)] = nd;
                pq.push({nd, idx(v, nf)});
            }
        }
    }
    return best;
}

// (A) Mọi đường trả về phải THỰC SỰ đi được.
static void testPathsAreLegal() {
    for (unsigned seed = 1; seed <= 6; ++seed) {
        hexsim::Match m = makeMatch(12, 12, 40, seed);
        const int budget = 40;
        RouteTable table(m, {}, budget);
        std::mt19937 rng(seed * 977u);
        int checked = 0;
        for (int trial = 0; trial < 400; ++trial) {
            int from = static_cast<int>(rng() % m.grid.cells.size());
            int to = static_cast<int>(rng() % m.grid.cells.size());
            if (from == to) continue;
            if (!hexpath::moveCostOf(m.grid.cells[from]).passable) continue;
            if (!hexpath::moveCostOf(m.grid.cells[to]).passable) continue;
            int fuel = static_cast<int>(rng() % (m.fuelCapacity + 1));
            for (const auto& opt : table.routes(from, fuel, 0u, to, budget)) {
                ++checked;
                int cell = from, f = fuel, steps = 0;
                bool ok = true;
                for (int next : opt.cells) {
                    auto nbs = hex::neighbors(hex::indexToOffset(cell, m.grid.width),
                                              m.grid.width, m.grid.height);
                    bool adj = false;
                    for (const auto& o : nbs)
                        if (hex::offsetToIndex(o, m.grid.width) == next) adj = true;
                    if (!adj) { expect(false, "duong di co buoc nhay khong ke nhau"); ok = false; break; }
                    hexpath::MoveCost mc = hexpath::moveCostOf(m.grid.cells[cell]);
                    if (!mc.passable) { expect(false, "xuat phat tu o khong di duoc"); ok = false; break; }
                    if (!hexpath::moveCostOf(m.grid.cells[next]).passable) {
                        expect(false, "di vao ao"); ok = false; break;
                    }
                    if (f < mc.fuel) { expect(false, "am nhien lieu giua duong"); ok = false; break; }
                    f -= mc.fuel;
                    steps += mc.steps;
                    cell = next;
                }
                if (!ok) break;
                expect(cell == to, "duong di khong ket thuc tai dich");
                expect(steps == opt.steps, "steps bao ve khong khop chi phi that: " +
                                               std::to_string(steps) + " vs " +
                                               std::to_string(opt.steps));
                expect(f == opt.endFuel, "endFuel bao ve khong khop: " + std::to_string(f) +
                                             " vs " + std::to_string(opt.endFuel));
                expect(opt.steps <= budget, "vuot ngan sach buoc");
            }
        }
        expect(checked > 200, "seed " + std::to_string(seed) + ": qua it duong duoc kiem tra");
    }
}

// (B) Số bước ít nhất phải BẰNG chuẩn vét cạn — bảng là chính xác, không xấp xỉ.
static void testMatchesBruteForce() {
    int compared = 0, mismatch = 0;
    for (unsigned seed = 1; seed <= 4; ++seed) {
        hexsim::Match m = makeMatch(10, 10, 30, seed);
        const int budget = 30;
        RouteTable table(m, {}, budget);
        std::mt19937 rng(seed * 31337u);
        for (int trial = 0; trial < 120; ++trial) {
            int from = static_cast<int>(rng() % m.grid.cells.size());
            int to = static_cast<int>(rng() % m.grid.cells.size());
            if (from == to) continue;
            if (!hexpath::moveCostOf(m.grid.cells[from]).passable) continue;
            if (!hexpath::moveCostOf(m.grid.cells[to]).passable) continue;
            int fuel = static_cast<int>(rng() % (m.fuelCapacity + 1));
            int truth = bruteForceMinSteps(m, from, fuel, to, budget);
            const auto& opts = table.routes(from, fuel, 0u, to, budget);
            ++compared;
            if (truth < 0) {
                if (!opts.empty()) {
                    ++mismatch;
                    expect(false, "bang tim ra duong ma vet can noi la khong the");
                }
                continue;
            }
            if (opts.empty()) {
                ++mismatch;
                expect(false, "bang bo sot duong ma vet can tim duoc (" +
                                  std::to_string(truth) + " buoc)");
                continue;
            }
            if (opts.front().steps != truth) {
                ++mismatch;
                expect(false, "so buoc it nhat lech: bang=" + std::to_string(opts.front().steps) +
                                  " vet can=" + std::to_string(truth));
            }
        }
    }
    expect(compared > 200, "qua it truong hop duoc doi chieu");
    std::cout << "  doi chieu vet can: " << compared << " truong hop, " << mismatch << " lech\n";
}

// Hub: đứng cách hub trong tầm với thì phải đi được xa hơn hẳn so với không hub.
static void testHubExtendsRange() {
    hexsim::Match m = makeMatch(14, 14, 12, 7);
    // Ép một hành lang đồng bằng để chắc chắn có đường đi.
    for (int r = 0; r < m.grid.height; ++r) m.grid.cells[r * m.grid.width + 0] = {hexpath::Terrain::Plains, {}};
    const int budget = 60;
    int start = 0;
    int mid = (m.grid.height / 2) * m.grid.width;
    int far = (m.grid.height - 1) * m.grid.width;

    RouteTable noHub(m, {}, budget);
    RouteTable withHub(m, {HubWindow{mid, 0}}, budget);

    const auto& a = noHub.routes(start, m.fuelCapacity, 0u, far, budget);
    const auto& b = withHub.routes(start, m.fuelCapacity, 1u, far, budget);
    expect(!b.empty(), "co hub: phai toi duoc dich xa");
    if (!b.empty() && !a.empty())
        expect(b.front().endFuel >= a.front().endFuel,
               "co hub ma xang con lai khong nhieu hon");
    if (!b.empty())
        expect(b.front().endFuel <= m.fuelCapacity, "endFuel vuot dung luong binh");
}

// Đích trùng ô đang đứng: phải trả phương án "ra rồi quay lại" (vì thu udon chỉ
// tính khi HOÀN THÀNH một lệnh đi VÀO ô điểm đến).
static void testSameCellGivesCycle() {
    hexsim::Match m = makeMatch(8, 8, 20, 3);
    for (auto& c : m.grid.cells) c = {hexpath::Terrain::Plains, {}};
    RouteTable table(m, {}, 20);
    const auto& opts = table.routes(9, 20, 0u, 9, 20);
    expect(!opts.empty(), "cung o: phai co phuong an ra-roi-quay-lai");
    if (!opts.empty()) {
        expect(opts.front().cells.size() == 2, "chu trinh phai gom dung 2 nuoc di");
        expect(opts.front().cells.back() == 9, "chu trinh phai ket thuc tai chinh o do");
        expect(opts.front().steps == 4, "dong bang: 2+2 = 4 buoc");
    }
}

int main() {
    testPathsAreLegal();
    testMatchesBruteForce();
    testHubExtendsRange();
    testSameCellGivesCycle();
    if (failures == 0) std::cout << "test_route_table: OK\n";
    else std::cout << "test_route_table: " << failures << " FAILURES\n";
    return failures == 0 ? 0 : 1;
}

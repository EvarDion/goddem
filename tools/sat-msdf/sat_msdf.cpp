// SAT MSDF/SDF/MTSDF generator built directly against Godot's bundled
// thirdparty/msdfgen 1.13 (same source as modules/msdfgen). Reads a simple
// binary cell-contour job and writes per-cell SDF (R8), MSDF (RGBA8) and
// MTSDF (RGBA8, alpha = true SDF) buffers.

#include <msdfgen.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Point { float x, y; };
struct Contour { std::vector<Point> pts; };
struct Cell {
    int width = 0, height = 0;
    float pixelRange = 8.0f;
    std::vector<Contour> contours;
    std::vector<uint8_t> sdf;   // width*height
    std::vector<uint8_t> msdf;  // width*height*4 (A=0)
    std::vector<uint8_t> mtsdf; // width*height*4 (A=true SDF)
};

template <typename T>
bool readPod(std::ifstream &in, T &v) {
    return bool(in.read(reinterpret_cast<char *>(&v), sizeof(T)));
}

uint8_t toByte(float v) {
    float x = v * 256.0f;
    if (x <= 0.0f) return 0;
    if (x >= 255.0f) return 255;
    return (uint8_t)x;
}

bool readJob(const std::string &path, std::vector<Cell> &cells) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    char magic[4];
    uint32_t version = 0, count = 0;
    if (!in.read(magic, 4) || std::memcmp(magic, "SATV", 4) != 0) return false;
    if (!readPod(in, version) || version != 1) return false;
    if (!readPod(in, count)) return false;
    cells.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        Cell &c = cells[i];
        uint32_t contourCount = 0;
        if (!readPod(in, c.width) || !readPod(in, c.height) || !readPod(in, c.pixelRange) || !readPod(in, contourCount)) return false;
        if (c.width <= 0 || c.height <= 0 || c.width > 2048 || c.height > 2048 || c.pixelRange <= 0.0f) return false;
        c.contours.resize(contourCount);
        for (uint32_t ci = 0; ci < contourCount; ci++) {
            uint32_t ptCount = 0;
            if (!readPod(in, ptCount) || ptCount > 100000) return false;
            c.contours[ci].pts.resize(ptCount);
            for (uint32_t pi = 0; pi < ptCount; pi++) {
                if (!readPod(in, c.contours[ci].pts[pi].x) || !readPod(in, c.contours[ci].pts[pi].y)) return false;
            }
        }
    }
    return true;
}

bool buildShape(const Cell &cell, msdfgen::Shape &shape) {
    shape.contours.clear();
    shape.inverseYAxis = false;
    for (const Contour &c : cell.contours) {
        if (c.pts.size() < 3) continue;
        msdfgen::Contour &contour = shape.addContour();
        for (size_t i = 0; i < c.pts.size(); i++) {
            const Point &a = c.pts[i];
            const Point &b = c.pts[(i + 1) % c.pts.size()];
            if (a.x == b.x && a.y == b.y) continue;
            contour.addEdge(new msdfgen::LinearSegment(msdfgen::Point2(a.x, a.y), msdfgen::Point2(b.x, b.y)));
        }
        if (contour.edges.size() < 2) {
            shape.contours.pop_back();
        }
    }
    if (shape.contours.empty()) return false;
    shape.normalize();
    shape.orientContours();
    return shape.validate();
}

void generateCell(Cell &cell) {
    const size_t n = (size_t)cell.width * cell.height;
    cell.sdf.assign(n, 0);
    cell.msdf.assign(n * 4, 0);
    cell.mtsdf.assign(n * 4, 0);
    msdfgen::Shape shape;
    if (!buildShape(cell, shape)) {
        // Empty or invalid cell: all-zero fields (outside) are already set.
        return;
    }
    const msdfgen::Projection projection(msdfgen::Vector2(1.0, 1.0), msdfgen::Vector2(0.0, 0.0));
    const msdfgen::Range range(cell.pixelRange);
    msdfgen::Bitmap<float, 1> sdf(cell.width, cell.height);
    msdfgen::Bitmap<float, 3> msdf(cell.width, cell.height);
    msdfgen::Bitmap<float, 4> mtsdf(cell.width, cell.height);
    msdfgen::generateSDF(sdf, shape, projection, range, msdfgen::GeneratorConfig(true));
    msdfgen::edgeColoringSimple(shape, 3.0);
    const msdfgen::MSDFGeneratorConfig cfg(true, msdfgen::ErrorCorrectionConfig());
    msdfgen::generateMSDF(msdf, shape, projection, range, cfg);
    msdfgen::generateMTSDF(mtsdf, shape, projection, range, cfg);
    for (int y = 0; y < cell.height; y++) {
        for (int x = 0; x < cell.width; x++) {
            size_t idx = (size_t)y * cell.width + x;
            cell.sdf[idx] = toByte(sdf(x, y)[0]);
            const float *m = msdf(x, y);
            uint8_t *mo = &cell.msdf[idx * 4];
            mo[0] = toByte(m[0]);
            mo[1] = toByte(m[1]);
            mo[2] = toByte(m[2]);
            mo[3] = 0;
            const float *mt = mtsdf(x, y);
            uint8_t *mto = &cell.mtsdf[idx * 4];
            mto[0] = toByte(mt[0]);
            mto[1] = toByte(mt[1]);
            mto[2] = toByte(mt[2]);
            mto[3] = toByte(mt[3]);
        }
    }
}

} // namespace

int main(int argc, char **argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: %s <job.bin> <out.bin>\n", argv[0]);
        return 2;
    }
    std::vector<Cell> cells;
    if (!readJob(argv[1], cells)) {
        std::fprintf(stderr, "failed to read job %s\n", argv[1]);
        return 1;
    }
    auto t0 = std::chrono::steady_clock::now();
    unsigned hw = std::thread::hardware_concurrency();
    if (hw == 0) hw = 4;
    hw = std::min<unsigned>(hw, 16u);
    std::atomic<size_t> next{ 0 };
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < hw; t++) {
        threads.emplace_back([&]() {
            for (;;) {
                size_t i = next.fetch_add(1);
                if (i >= cells.size()) break;
                generateCell(cells[i]);
            }
        });
    }
    for (std::thread &t : threads) t.join();
    auto t1 = std::chrono::steady_clock::now();

    std::ofstream out(argv[2], std::ios::binary);
    if (!out) {
        std::fprintf(stderr, "failed to open output %s\n", argv[2]);
        return 1;
    }
    const char magic[4] = { 'S', 'A', 'T', 'F' };
    const uint32_t version = 1;
    const uint32_t count = (uint32_t)cells.size();
    out.write(magic, 4);
    out.write(reinterpret_cast<const char *>(&version), sizeof(version));
    out.write(reinterpret_cast<const char *>(&count), sizeof(count));
    for (const Cell &c : cells) {
        out.write(reinterpret_cast<const char *>(&c.width), sizeof(c.width));
        out.write(reinterpret_cast<const char *>(&c.height), sizeof(c.height));
        out.write(reinterpret_cast<const char *>(c.sdf.data()), c.sdf.size());
        out.write(reinterpret_cast<const char *>(c.msdf.data()), c.msdf.size());
        out.write(reinterpret_cast<const char *>(c.mtsdf.data()), c.mtsdf.size());
    }
    if (!out) {
        std::fprintf(stderr, "failed writing output\n");
        return 1;
    }
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    size_t bytes = 0;
    for (const Cell &c : cells) bytes += c.sdf.size() + c.msdf.size() + c.mtsdf.size();
    std::fprintf(stderr, "SAT_MSDF cells=%u threads=%u gen_ms=%.2f out_mb=%.2f\n",
            count, hw, ms, double(bytes) / (1024.0 * 1024.0));
    return 0;
}

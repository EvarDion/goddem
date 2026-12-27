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

struct Point {
	float x = 0.0f;
	float y = 0.0f;
};

struct Contour {
	std::vector<Point> pts;
};

struct Cell {
	int width = 0, height = 0;
	float pixelRange = 8.0f;
	std::vector<Contour> contours;
	std::vector<uint8_t> sdf; // width*height
	std::vector<uint8_t> msdf; // width*height*4 (A=0)
	std::vector<uint8_t> mtsdf; // width*height*4 (A=true SDF)
};

/// @brief Per-worker timing statistics produced by runWorkers().
struct WorkerStats {
	/// Number of worker threads actually spawned.
	unsigned threadCount = 0;
	/// Wall-clock generation duration in milliseconds.
	double elapsedMs = 0.0;
};

/**
 * @brief Reads one trivially copyable value from a binary input stream.
 *
 * Reads exactly `sizeof(T)` bytes from the stream into `v`.
 *
 * @tparam T Trivially copyable type to read.
 * @param in Open binary input stream positioned at the value to read.
 * @param v Destination value; overwritten with the bytes read from the stream.
 *
 * @return `true` if all bytes were read successfully, `false` on truncation or
 *         stream failure.
 *
 * @par Side effects
 * Advances the stream position by `sizeof(T)` bytes on success. Leaves `v`
 * partially modified if the stream ends in the middle of the read.
 *
 * @par Thread safety
 * Not thread-safe with respect to the same stream. Separate streams may be
 * read concurrently by different threads.
 *
 * @par Performance
 * One formatted stream read per call; intended for cold startup/job parsing,
 * not hot paths.
 *
 * @par Limitations
 * Uses the host byte order and assumes the job file was written with the same
 * endianness and type sizes.
 */
template <typename T>
bool readPod(std::ifstream &in, T &v) {
	return bool(in.read(reinterpret_cast<char *>(&v), sizeof(T)));
}

/**
 * @brief Quantises a normalised SDF/MSDF channel value to an 8-bit texel.
 *
 * Scales the input by 256 and clamps it to the `[0, 255]` byte range using
 * truncation (the same convention used by the SAT field outputs).
 *
 * @param v Signed distance or channel value in normalised units where 1.0 maps
 *          to 256.
 *
 * @return Clamped, truncated value in `[0, 255]`.
 *
 * @par Side effects
 * None.
 *
 * @par Thread safety
 * Thread-safe: pure function with no shared state.
 *
 * @par Performance
 * Branching clamp/truncation per channel; called once per output pixel per
 * field, so it is part of the hot packing loop.
 *
 * @par Limitations
 * Truncates instead of rounding, and values `<= 0.0f` (including NaN) become 0
 * while values `>= 255.0f` saturate to 255.
 */
uint8_t toByte(float v) {
	float x = v * 256.0f;
	if (x <= 0.0f) return 0;
	if (x >= 255.0f) return 255;
	return (uint8_t)x;
}

/**
 * @brief Parses a binary SAT job file into a list of cells.
 *
 * The input format is: 4-byte magic "SATV", `uint32_t` version (must be 1),
 * `uint32_t` cell count, followed per cell by `int32_t` width and height,
 * `float` pixelRange and `uint32_t` contour count. Each contour is a
 * `uint32_t` point count followed by that many `(float x, float y)` points.
 *
 * @param path Path to the binary job file.
 * @param cells Output vector resized and filled with the parsed cells.
 *
 * @return `true` on success; `false` if the file cannot be opened, the header
 *         is invalid, or any cell/contour data is malformed, truncated, or out
 *         of range.
 *
 * @par Side effects
 * Opens and reads `path`. On failure, `cells` may contain partially parsed
 * entries; on success, any previous contents of `cells` are replaced.
 *
 * @par Thread safety
 * Thread-safe: operates only on its arguments and the local file stream.
 * Callers must ensure `cells` is not concurrently accessed.
 *
 * @par Performance
 * Sequential binary I/O with per-value stream reads; intended for one-time job
 * loading. Reserves the cell vector once based on the header count.
 *
 * @par Limitations
 * Requires host byte order matching the writer, caps cell dimensions at
 * 2048x2048, caps contours per cell at 100000 points, and only supports job
 * version 1.
 */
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

/**
 * @brief Builds an msdfgen shape from the polygon contours of a cell.
 *
 * Converts each closed contour in `cell` into linear edges (skipping
 * degenerate zero-length edges and contours with fewer than two edges),
 * normalises the shape and orients its contours for correct fill winding.
 *
 * @param cell Source cell whose contours are converted.
 * @param shape Output msdfgen shape; cleared and repopulated on success.
 *
 * @return `true` if the shape contains at least one valid contour and passes
 *         `msdfgen::Shape::validate()`; `false` for empty or invalid geometry.
 *
 * @par Side effects
 * Owns newly allocated `msdfgen::LinearSegment` edges through `shape`'s
 * contour edge holders. Modifies `shape`; does not mutate `cell`.
 *
 * @par Thread safety
 * Thread-safe when called with distinct `shape` instances and a shared,
 * immutable `cell`, as is done by the worker threads.
 *
 * @par Performance
 * Allocates one edge per segment plus vector growth during shape building;
 * runs once per cell before rasterisation.
 *
 * @par Limitations
 * Only linear segments are supported (no quadratic/cubic curves), zero-length
 * edges are dropped, and contours with fewer than two non-degenerate edges
 * are discarded.
 */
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

/**
 * @brief Generates the SDF, MSDF and MTSDF byte buffers for one cell.
 *
 * Rasterises the cell's shape with msdfgen and packs the resulting fields into
 * `cell.sdf` (8-bit red channel), `cell.msdf` (RGBA8 with alpha forced to 0)
 * and `cell.mtsdf` (RGBA8 where alpha is the true SDF channel).
 *
 * @param cell Cell to process; its generated field vectors are (re)allocated
 *             and filled.
 *
 * @par Side effects
 * Replaces `cell.sdf`, `cell.msdf` and `cell.mtsdf`. For empty or invalid cells
 * the buffers are still allocated and left as all zeros (outside field). Does
 * not read any global mutable state.
 *
 * @par Thread safety
 * Thread-safe for distinct `cell` objects. Safe to call concurrently from
 * multiple workers because each invocation uses only stack/local msdfgen
 * objects and writes only to its own `cell`.
 *
 * @par Performance
 * Dominated by msdfgen rasterisation and error correction; the worker pool in
 * runWorkers() parallelises cells. Packing is a tight per-pixel loop calling
 * toByte() for every channel.
 *
 * @par Limitations
 * Geometry is limited to linear segments and the fixed projection
 * `(1, 1)`/`(0, 0)`. Edge colouring uses the simple colouring strategy with
 * angle threshold 3.0. Cells with fewer than two non-degenerate edges in every
 * contour produce all-zero fields.
 */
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

/**
 * @brief Parses the command-line arguments for the SAT MSDF generator.
 *
 * @param argc Argument count passed to `main()`.
 * @param argv Argument vector passed to `main()`.
 * @param r_jobPath Receives the input job file path on success.
 * @param r_outputPath Receives the output file path on success.
 *
 * @return `0` on success, `2` if the argument count is incorrect (usage is
 *         printed to `stderr`).
 *
 * @par Side effects
 * Prints the usage line to `stderr` on failure; writes the output parameters
 * only when parsing succeeds.
 *
 * @par Thread safety
 * Called once on the main thread before worker threads are created; not
 * designed for concurrent use with shared output parameters.
 *
 * @par Performance
 * O(1); negligible.
 *
 * @par Limitations
 * Requires exactly two positional arguments and performs no file existence
 * checks.
 */
int parseArgs(int argc, char **argv, const char *&r_jobPath, const char *&r_outputPath) {
	if (argc != 3) {
		std::fprintf(stderr, "usage: %s <job.bin> <out.bin>\n", argv[0]);
		return 2;
	}
	r_jobPath = argv[1];
	r_outputPath = argv[2];
	return 0;
}

/**
 * @brief Generates all cells using a bounded pool of worker threads.
 *
 * Spawns up to 16 worker threads (or the hardware concurrency reported by
 * `std::thread::hardware_concurrency()`, defaulting to 4 when unknown). Workers
 * claim cells by atomically incrementing a shared index and call
 * generateCell() on each claimed cell.
 *
 * @param cells Cells to generate; each entry is processed exactly once.
 * @param r_stats Receives the worker thread count and elapsed generation time.
 *
 * @return Wall-clock generation duration in milliseconds (from before worker
 *         creation to after all workers are joined).
 *
 * @par Side effects
 * Mutates each cell's generated field buffers and blocks until all worker
 * threads have joined. Prints nothing.
 *
 * @par Thread safety
 * Must be called from a single owner thread; it creates and joins its own
 * worker threads. Each worker writes to a distinct cell because the atomic
 * next index assigns each cell to exactly one worker. `cells` must remain
 * valid and must not be resized or otherwise accessed until the function
 * returns.
 *
 * @par Performance
 * Parallelises cell generation across up to 16 hardware threads; an atomic
 * fetch-add claims a cell per iteration, so the per-cell overhead is one
 * atomic operation plus thread scheduling.
 *
 * @par Limitations
 * Non-configurable thread cap (16), no cancellation support, and very small
 * jobs may spend more time spawning/joining threads than generating cells.
 */
double runWorkers(std::vector<Cell> &cells, WorkerStats &r_stats) {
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
	r_stats.threadCount = hw;
	r_stats.elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
	return r_stats.elapsedMs;
}

/**
 * @brief Writes generated cell buffers to the binary SAT field output file.
 *
 * Output format: 4-byte magic "SATF", `uint32_t` version (1), `uint32_t` cell
 * count, followed per cell by `int32_t` width and height and the raw `sdf`,
 * `msdf` and `mtsdf` byte buffers in that order.
 *
 * @param path Path of the output file to create or overwrite.
 * @param cells Generated cells to serialise.
 *
 * @return `true` if the file was opened and all bytes were written
 *         successfully; `false` on open or write failure.
 *
 * @par Side effects
 * Creates/truncates `path` and writes its contents. Prints an error message to
 * `stderr` on failure.
 *
 * @par Thread safety
 * Called once after all worker threads have joined; not intended for
 * concurrent calls on the same path.
 *
 * @par Performance
 * Sequential binary writes of the complete field buffers; sizes are known in
 * advance so no extra copies are made.
 *
 * @par Limitations
 * Writes host byte order and assumes the cell buffers have already been
 * generated (passing ungenerated cells would write empty buffers). Errors are
 * reported only as a boolean and a `stderr` message.
 */
bool writeOutput(const std::string &path, const std::vector<Cell> &cells) {
	std::ofstream out(path, std::ios::binary);
	if (!out) {
		std::fprintf(stderr, "failed to open output %s\n", path.c_str());
		return false;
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
		return false;
	}
	return true;
}

} // namespace

/**
 * @brief Entry point for the SAT MSDF/SDF/MTSDF generator command-line tool.
 *
 * Parses `<job.bin> <out.bin>`, loads the job, generates all cells with worker
 * threads, writes the resulting field file, and prints a summary line with
 * cell count, thread count, generation time and output size to `stderr`.
 *
 * @param argc Argument count; must be 3 for valid invocation.
 * @param argv Argument vector: program name, input job path, output path.
 *
 * @return `0` on success, `1` if reading the job or writing the output fails,
 *         `2` for incorrect command-line usage.
 *
 * @par Side effects
 * Reads the job file, writes the output file, prints usage/errors and a
 * statistics line to `stderr`, and spawns/joins worker threads.
 *
 * @par Thread safety
 * Runs on the process main thread; worker threads are created and joined
 * inside runWorkers() before writing output. No global mutable state is used.
 *
 * @par Performance
 * Job loading and output writing are serial; pixel-field generation is
 * parallelised across up to 16 worker threads by runWorkers().
 *
 * @par Limitations
 * Requires the exact version-1 job and output binary formats; all cells are
 * held in memory simultaneously. Exits with a non-zero code on any failure.
 */
int main(int argc, char **argv) {
	const char *jobPath = nullptr;
	const char *outputPath = nullptr;
	const int parseStatus = parseArgs(argc, argv, jobPath, outputPath);
	if (parseStatus != 0) return parseStatus;
	std::vector<Cell> cells;
	if (!readJob(jobPath, cells)) {
		std::fprintf(stderr, "failed to read job %s\n", jobPath);
		return 1;
	}
	WorkerStats stats;
	runWorkers(cells, stats);
	if (!writeOutput(outputPath, cells)) {
		return 1;
	}
	size_t bytes = 0;
	for (const Cell &c : cells) bytes += c.sdf.size() + c.msdf.size() + c.mtsdf.size();
	const uint32_t count = (uint32_t)cells.size();
	std::fprintf(stderr, "SAT_MSDF cells=%u threads=%u gen_ms=%.2f out_mb=%.2f\n",
			count, stats.threadCount, stats.elapsedMs, double(bytes) / (1024.0 * 1024.0));
	return 0;
}

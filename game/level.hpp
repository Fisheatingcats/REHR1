#pragma once

#include <cstdint>
#include <istream>
#include <string>
#include <vector>

namespace heroroad {

constexpr int kCellSize = 40;
enum class TerrainSite { Fly, OnFloor, Climb };
struct TerrainPoint { int x, y; TerrainSite site; };

// bg/mapdealer.as cell kinds 0-16. Kinds 0-4 cover the village and first
// level; 5-16 are the sloped and half-height floor pieces used by later
// maps. Each cell keeps its own persisted footY, as the MovieClip does.
// Feet are a point; collision bounds used for fighting are a different concept.
class SourceLevel {
public:
    bool read(std::istream& input, std::string& error);
    int width() const { return width_; }
    int height() const { return height_; }
    int pixelWidth() const { return width_ * kCellSize; }
    int pixelHeight() const { return height_ * kCellSize; }
    int spawnX() const { return spawnX_; }
    int spawnY() const { return spawnY_; }
    int id() const { return id_; }
    int cell(int column, int row) const;
    std::uint64_t identity() const { return identity_; }
    TerrainPoint move(TerrainPoint before, int targetX, int targetY) const;
    bool canClimb(int x, int y) const;
    // 坡面格子的 footY 会在移动时被写入并在帧间保留,属于可影响后续 tick 的
    // 状态;快照读写它以保证回滚逐字节一致。
    const std::vector<int>& footState() const { return foot_; }
    bool restoreFootState(const std::vector<int>& foot) {
        if (foot.size() != cells_.size()) { return false; }
        foot_ = foot;
        return true;
    }
    const std::vector<int>& terrainCells() const { return cells_; }

private:
    int checkX(int x, int y, int targetX, int targetY, TerrainSite site) const;
    int checkY(int x, int y, int targetX, int targetY, TerrainSite site) const;
    TerrainPoint checkSite(int x, int y, TerrainSite previous) const;
    int cellXOf(int x) const { return x / kCellSize; }
    int rowOf(int y) const { return y / kCellSize; }
    int checkMoveX(int kind, int cellX, int cellY, int x, int y, int targetX, int targetY,
                   TerrainSite site) const;
    int checkMoveY(int kind, int cellX, int cellY, int x, int y, int targetX, int targetY,
                   TerrainSite site) const;
    TerrainPoint checkNew(int kind, int cellX, int cellY, int x, int y, int targetX, int targetY,
                          TerrainSite site) const;
    int flooy(int kind, int cellX, int x) const;
    int& footY(int column, int row) const;
    int width_ = 0, height_ = 0, spawnX_ = 0, spawnY_ = 0, id_ = 0;
    std::vector<int> cells_;
    // allMapCell.footY is a field on each placed cell and survives between
    // frames; tryMove is const from the scene's point of view.
    mutable std::vector<int> foot_;
    std::uint64_t identity_ = 0;
};

} // namespace heroroad

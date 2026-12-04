#include "game/level.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace heroroad {
namespace {
int rowAboveFeet(int y) { return (y + kCellSize - 1) / kCellSize - 1; }
bool isDigest(const std::string& text) {
    return text.size() == 64 && text.find_first_not_of("0123456789abcdef") == std::string::npos;
}
// Math.floor for the non-negative values produced by the map formulas.
int floorInt(double value) { return static_cast<int>(std::floor(value)); }
}

bool SourceLevel::read(std::istream& input, std::string& error) {
    SourceLevel next;
    std::string magic, swfHash, sourceHash;
    int size = 0;
    if (!(input >> magic >> next.id_ >> next.width_ >> next.height_ >> size >> next.spawnX_ >> next.spawnY_ >> swfHash >> sourceHash) ||
        magic != "YONGZHE_LEVEL_V1" || size != kCellSize || next.id_ < 0 || next.id_ > 100 ||
        next.width_ < 5 || next.width_ > 256 || next.height_ < 5 || next.height_ > 128 ||
        !isDigest(swfHash) || !isDigest(sourceHash)) {
        error = "Invalid level header, dimensions or source hashes"; return false;
    }
    if (next.spawnX_ <= 40 || next.spawnX_ >= (next.width_ - 2) * 40 ||
        next.spawnY_ <= 40 || next.spawnY_ >= (next.height_ - 2) * 40) {
        error = "Spawn is outside the original actor movement bounds"; return false;
    }
    next.cells_.resize(next.width_ * next.height_);
    for (int& value : next.cells_) {
        if (!(input >> value) || value < 0 || value > 16) {
            error = "Truncated level or unsupported cell kind; only 0 through 16 are implemented"; return false;
        }
    }
    std::string extra;
    if (input >> extra) { error = "Unexpected content after level grid"; return false; }
    if (next.cell(next.spawnX_ / 40, rowAboveFeet(next.spawnY_)) == 2) {
        error = "Spawn is inside a solid cell"; return false;
    }
    next.identity_ = 14695981039346656037ull;
    const auto add = [&next](unsigned char value) { next.identity_ = (next.identity_ ^ value) * 1099511628211ull; };
    for (int value : {next.id_, next.width_, next.height_, next.spawnX_, next.spawnY_}) {
        for (int byte = 0; byte < 4; ++byte) { add(static_cast<unsigned char>(static_cast<unsigned>(value) >> (byte * 8))); }
    }
    for (char c : swfHash + sourceHash) { add(static_cast<unsigned char>(c)); }
    for (int value : next.cells_) { add(static_cast<unsigned char>(value)); }
    next.foot_.assign(next.width_ * next.height_, 0);
    *this = std::move(next);
    error.clear();
    return true;
}

int SourceLevel::cell(int column, int row) const {
    if (column < 0 || column >= width_ || row < 0 || row >= height_) { return 2; }
    return cells_[row * width_ + column];
}

int& SourceLevel::footY(int column, int row) const {
    static int outside = 0;
    if (column < 0 || column >= width_ || row < 0 || row >= height_ || foot_.size() != cells_.size()) {
        return outside;
    }
    return foot_[row * width_ + column];
}

int SourceLevel::flooy(int kind, int cellX, int x) const {
    const bool slopeLeft = kind == 5 || kind == 7 || kind == 9 || kind == 11 || kind == 13 || kind == 15;
    const double relative = slopeLeft ? (40.0 - x + cellX) : (x - cellX);
    double value = 40.0 - relative / 40.0 * 20.0;
    if (kind == 7 || kind == 11 || kind == 15 || kind == 8 || kind == 12 || kind == 16) { value -= 20.0; }
    return floorInt(value);
}

int SourceLevel::checkMoveX(int kind, int cellX, int cellY, int x, int y, int targetX, int targetY,
                            TerrainSite site) const {
    const auto slopePassThrough = [&]() {
        return site == TerrainSite::Fly && targetY <= cellY + flooy(kind, cellX, x) &&
               targetY >= cellY + flooy(kind, cellX, targetX);
    };
    switch (kind) {
        case 2:
            if (x <= cellX) { return cellX - 1; }
            if (x >= cellX + 40) { return cellX + 41; }
            return x;
        case 5: case 6: case 7: case 8: case 9: case 10: case 11: case 12:
            return slopePassThrough() ? x : targetX;
        case 13:
            if (targetY >= cellY + 20 && x <= cellX) { return cellX - 1; }
            return slopePassThrough() ? x : targetX;
        case 14:
            if (targetY >= cellY + 20 && x >= cellX + 40) { return cellX + 41; }
            return slopePassThrough() ? x : targetX;
        case 15:
            if (x <= cellX) { return cellX - 1; }
            if (x >= cellX + 40 && y > cellY + 20) { return cellX + 41; }
            return slopePassThrough() ? x : targetX;
        case 16:
            if (x <= cellX && y > cellY + 20) { return cellX - 1; }
            if (x >= cellX + 40) { return cellX + 41; }
            return slopePassThrough() ? x : targetX;
        default:
            return targetX;
    }
}

int SourceLevel::checkMoveY(int kind, int cellX, int cellY, int x, int y, int targetX, int targetY,
                            TerrainSite site) const {
    (void)x;
    const auto slopeLimit = [&]() {
        const int foot = flooy(kind, cellX, targetX);
        return targetY - cellY >= foot && y - cellY < foot ? cellY + foot : targetY;
    };
    switch (kind) {
        case 1:
            if (targetY - cellY >= 40 &&
                ((y - cellY < 40 && site == TerrainSite::Fly) ||
                 (y - cellY <= 40 && site == TerrainSite::OnFloor))) {
                return cellY + 40;
            }
            return targetY;
        case 2:
            if (y <= cellY) { return cellY; }
            if (y >= cellY + 40) { return cellY + 41; }
            return y;
        case 4:
            if ((targetY - cellY >= 40 && y - cellY < 40 && site == TerrainSite::Fly) ||
                (y - cellY == 40 && site == TerrainSite::OnFloor)) {
                return cellY + 40;
            }
            return targetY;
        case 5: case 6: case 7: case 8: {
            const int first = slopeLimit();
            if (first != targetY) { return first; }
            const int foot = flooy(kind, cellX, targetX);
            if (targetY - cellY >= 40 &&
                ((y - cellY < 40 && site == TerrainSite::Fly) ||
                 (y - cellY <= 40 && targetY - cellY > foot && site == TerrainSite::OnFloor))) {
                return cellY + 40;
            }
            return targetY;
        }
        case 9: case 10: case 11: case 12:
            return slopeLimit();
        case 13: case 14: {
            if (y > cellY + 40) { return cellY + 41; }
            const int foot = flooy(kind, cellX, targetX);
            return targetY - cellY >= foot && y - cellY <= foot ? cellY + foot : targetY;
        }
        case 15: case 16: {
            if (y >= cellY + 40) { return cellY + 41; }
            const int foot = flooy(kind, cellX, targetX);
            return targetY - cellY >= foot && y - cellY <= foot ? cellY + foot : targetY;
        }
        default:
            return targetY;
    }
}

TerrainPoint SourceLevel::checkNew(int kind, int cellX, int cellY, int x, int y, int targetX,
                                   int targetY, TerrainSite site) const {
    (void)x;
    if (kind < 5) { return {targetX, targetY, site}; }
    const bool guarded = kind >= 5 && kind <= 8;
    if (site == TerrainSite::OnFloor && (!guarded || y != cellY + 40)) {
        const int foot = flooy(kind, cellX, targetX);
        footY(cellX / 40, cellY / 40) = foot;
        targetY = cellY + foot;
    }
    return {targetX, targetY, site};
}

int SourceLevel::checkX(int x, int y, int targetX, int targetY, TerrainSite site) const {
    if (x == targetX) { return targetX; }
    const int startColumn = x / kCellSize, startRow = rowAboveFeet(y);
    const int endColumn = targetX / kCellSize, endRow = rowAboveFeet(targetY);
    const int startKind = cell(startColumn, startRow);
    const int endKind = cell(endColumn, endRow);
    if (startColumn == endColumn && startRow == endRow) {
        return checkMoveX(endKind, endColumn * kCellSize, endRow * kCellSize, x, y, targetX, targetY, site);
    }
    const int first = checkMoveX(startKind, startColumn * kCellSize, startRow * kCellSize,
                                 x, y, targetX, targetY, site);
    if (first != targetX) { return first; }
    return checkMoveX(endKind, endColumn * kCellSize, endRow * kCellSize, x, y, targetX, targetY, site);
}

int SourceLevel::checkY(int x, int y, int targetX, int targetY, TerrainSite site) const {
    if (y == targetY) { return targetY; }
    const int startColumn = x / kCellSize, startRow = rowAboveFeet(y);
    const int endColumn = targetX / kCellSize, endRow = rowAboveFeet(targetY);
    const int startKind = cell(startColumn, startRow);
    const int endKind = cell(endColumn, endRow);
    if (startColumn == endColumn && startRow == endRow) {
        return checkMoveY(endKind, endColumn * kCellSize, endRow * kCellSize, x, y, targetX, targetY, site);
    }
    const int first = checkMoveY(startKind, startColumn * kCellSize, startRow * kCellSize,
                                 x, y, targetX, targetY, site);
    if (first != targetY) { return first; }
    return checkMoveY(endKind, endColumn * kCellSize, endRow * kCellSize, x, y, targetX, targetY, site);
}

TerrainPoint SourceLevel::checkSite(int x, int y, TerrainSite previous) const {
    const auto at = [&](int column, int row, int pointX, int pointY) {
        const int kind = cell(column, row);
        const int cellX = column * kCellSize, cellY = row * kCellSize;
        TerrainSite result = previous;
        switch (kind) {
            case 0: result = TerrainSite::Fly; break;
            case 1: result = pointY == cellY + 40 ? TerrainSite::OnFloor : TerrainSite::Fly; break;
            case 2: result = TerrainSite::Fly; break;
            case 3:
                result = previous;
                if (pointX > cellX + 30 || pointX < cellX + 10) { result = TerrainSite::Fly; }
                break;
            case 4:
                result = previous;
                if (pointY == cellY + 40) { result = TerrainSite::OnFloor; }
                else if (pointX < cellX + 10 || pointX > cellX + 30) { result = TerrainSite::Fly; }
                break;
            case 5: case 6: case 7: case 8: {
                int& foot = footY(column, row);
                if (previous == TerrainSite::OnFloor && pointY != cellY + 40) {
                    foot = flooy(kind, cellX, pointX);
                    pointY = cellY + foot;
                }
                result = pointY == cellY + 40 || pointY == cellY + foot ? TerrainSite::OnFloor : TerrainSite::Fly;
                break;
            }
            case 9: case 10: {
                int& foot = footY(column, row);
                if (previous == TerrainSite::OnFloor) { foot = flooy(kind, cellX, pointX); pointY = cellY + foot; }
                result = pointY == cellY + foot ? TerrainSite::OnFloor : TerrainSite::Fly;
                break;
            }
            case 11: case 12: {
                int& foot = footY(column, row);
                if (previous == TerrainSite::OnFloor && pointY != cellY + 40) {
                    foot = flooy(kind, cellX, pointX); pointY = cellY + foot;
                }
                result = pointY == cellY + foot ? TerrainSite::OnFloor : TerrainSite::Fly;
                break;
            }
            case 13: case 14: {
                int& foot = footY(column, row);
                if (previous == TerrainSite::OnFloor) { foot = flooy(kind, cellX, pointX); pointY = cellY + foot; }
                result = pointY >= cellY + foot ? TerrainSite::OnFloor : TerrainSite::Fly;
                break;
            }
            case 15: case 16: {
                int& foot = footY(column, row);
                if (previous == TerrainSite::OnFloor) { foot = flooy(kind, cellX, pointX); pointY = cellY + foot; }
                result = pointY == cellY + foot ? TerrainSite::OnFloor : TerrainSite::Fly;
                break;
            }
            default: break;
        }
        return TerrainPoint{pointX, pointY, result};
    };
    TerrainPoint result = at(x / kCellSize, rowAboveFeet(y), x, y);
    if (result.site == TerrainSite::Fly && y % kCellSize == 0) {
        result = at(x / kCellSize, y / kCellSize, x, y);
    }
    return result;
}

bool SourceLevel::canClimb(int x, int y) const {
    if (x < 0 || y <= 0 || x >= pixelWidth() || y > pixelHeight()) { return false; }
    const int kind = cell(x / 40, rowAboveFeet(y));
    return (kind == 3 || kind == 4) && x % 40 >= 10 && x % 40 <= 30;
}

TerrainPoint SourceLevel::move(TerrainPoint before, int targetX, int targetY) const {
    // allrole.dealMove clamps coordinates before mapdealer.tryMove.
    targetX = std::clamp(targetX, 41, (width_ - 2) * 40 - 1);
    targetY = std::clamp(targetY, 41, (height_ - 2) * 40 - 1);
    if (before.x == targetX && before.y == targetY) { return before; }
    if (targetX % 40 == 0) { targetX += targetX > before.x ? -1 : 1; }

    int x = targetX, y = targetY;
    // mapdealer.beforeMove: the cell under the feet may pre-adjust the target.
    const int column = before.x / kCellSize;
    const int row = rowAboveFeet(before.y);
    const int kind = cell(column, row);
    if (kind >= 5) {
        const auto adjusted = checkNew(kind, column * kCellSize, row * kCellSize,
                                       before.x, before.y, x, y, before.site);
        x = adjusted.x; y = adjusted.y;
    }
    if (before.site == TerrainSite::Fly && before.y % kCellSize == 0) {
        const int belowKind = cell(column, row + 1);
        const auto adjusted = checkNew(belowKind, column * kCellSize, (row + 1) * kCellSize,
                                       before.x, before.y, x, y, before.site);
        x = adjusted.x; y = adjusted.y;
    }

    if (std::abs(y - before.y) >= std::abs(x - before.x)) {
        y = checkY(before.x, before.y, before.x, y, before.site);
        x = checkX(before.x, y, x, y, before.site);
    } else {
        x = checkX(before.x, before.y, x, before.y, before.site);
        y = checkY(x, before.y, x, y, before.site);
    }
    return checkSite(x, y, before.site);
}

} // namespace heroroad

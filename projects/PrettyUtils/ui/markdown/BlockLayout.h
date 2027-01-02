#ifndef PRETTYTEXT_MARKDOWN_BLOCK_LAYOUT_H
#define PRETTYTEXT_MARKDOWN_BLOCK_LAYOUT_H

// Block-based geometry for the markdown renderer.
//
// A top-level markdown block owns its layout output with Y RELATIVE to the
// block top. BlockIndex is an order-statistic red-black tree over the blocks
// (selfDelta = block height, leftDelta = sum of left-subtree heights), so:
//   * a block's absolute Y is a prefix sum in O(log n),
//   * changing one block's height is O(log n) and leaves the others untouched.
// The global docText is the concatenation of the blocks' text; a block's
// items carry block-local doc offsets.

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "markdown.h"          // qmd::ElementPtr
#include "LayoutTypes.h"
#include "PrettyUtils/base/algorithm/RedBlackTree.h"

struct Block {
    qmd::ElementPtr element;        // top-level element (source of truth)
    size_t sourceOffset = SIZE_MAX; // source byte offset (anchors / future editing)
    float  height = 0.0f;           // measured block height
    std::string text;               // this block's rendered text (docText slice, UTF-8)
    uint64_t hash = 0;              // subtree content hash (incremental diff key)

    // Layout output, Y relative to the block top; doc offsets block-local.
    std::vector<LayoutTextRun>   textRuns;
    std::vector<LayoutRect>      rects;
    std::vector<LayoutLine>      lines;
    std::vector<LayoutShape>     shapes;
    std::vector<LayoutConnector> connectors;
    std::vector<LayoutBitmap>    bitmaps;
    std::vector<TextRect>        textRects;
    std::vector<LineBucket>      lineBuckets;
    std::vector<DetailsRect>     detailsRects;
    std::vector<TaskRect>        taskRects;
    std::vector<LinkRect>        linkRects;
    std::vector<CodeBlockInfo>   codeBlocks;
    std::vector<TableInfo>       tableRects;
    std::vector<TableCellRect>   tableCellRects;

    size_t docStart = 0, docLength = 0;  // this block's range in the global docText
    void*  node = nullptr;               // BlockNode* (owned by BlockIndex)

    // Retained DirectWrite geometry is a raw pointer, not RAII: release before
    // dropping the block.
    void releaseLayouts() {
        for (auto& r : textRuns) {
            if (r.layout) { r.layout->Release(); r.layout = nullptr; }
        }
        for (auto& s : shapes) {
            if (s.geometry) { s.geometry->Release(); s.geometry = nullptr; }
        }
    }
};

// Fixed-point height: the RB-tree aggregate (leftDelta) is maintained by
// add/sub across rotations, which drifts for float; integers stay exact.
struct BlockDelta {
    static constexpr int kUnit = 64;   // 1/64 px
    int64_t fixed = 0;
    BlockDelta() = default;
    static BlockDelta fromPx(float px) {
        BlockDelta d;
        d.fixed = (int64_t)std::llround(px * (float)kUnit);
        return d;
    }
    float px() const { return (float)fixed / (float)kUnit; }
    BlockDelta operator+(const BlockDelta& o) const { BlockDelta d; d.fixed = fixed + o.fixed; return d; }
    BlockDelta operator-(const BlockDelta& o) const { BlockDelta d; d.fixed = fixed - o.fixed; return d; }
    BlockDelta& operator+=(const BlockDelta& o) { fixed += o.fixed; return *this; }
    BlockDelta& operator-=(const BlockDelta& o) { fixed -= o.fixed; return *this; }
    bool IsZero() const { return fixed == 0; }
};

using BlockNode = RBTreeNode<BlockDelta, Block*>;

// Order-statistic index over the blocks.
class BlockIndex {
public:
    // The RB tree's SENTINEL is a template static member; BlockLayout.cpp
    // defines the one for BlockNode and this lazily falls back if needed.
    static BlockNode* sentinel() {
        if (BlockNode::SENTINEL == nullptr) {
            static BlockNode s(BlockDelta(), RB_BLACK);
            BlockNode::SENTINEL = &s;
        }
        return BlockNode::SENTINEL;
    }

    void clear() {
        destroySubtree(_root);
        _root = BlockNode::SENTINEL;
        _rightmost = BlockNode::SENTINEL;
        _totalFixed = 0;
    }

    void insert(Block* b) {
        if (_root == nullptr) clear();
        auto* z = new BlockNode(BlockDelta::fromPx(b->height));
        z->customData = b;
        if (_root == BlockNode::SENTINEL) {
            z->rbInsertRight(_root, z);
        } else {
            _rightmost->rbInsertRight(_root, z);
        }
        _rightmost = z;
        b->node = z;
        _totalFixed += z->selfDelta.fixed;
    }

    // Update one block's height, propagating the delta up in O(log n).
    void updateHeight(Block* b, float newHeight) {
        if (!b || !b->node) return;
        auto* node = static_cast<BlockNode*>(b->node);
        BlockDelta nd = BlockDelta::fromPx(newHeight);
        BlockDelta delta = nd - node->selfDelta;
        if (delta.fixed == 0) return;
        _totalFixed += delta.fixed;
        node->updateTreeMetadata(_root, node, delta, true);
    }

    float totalHeight() const { return (float)_totalFixed / (float)BlockDelta::kUnit; }

    // Absolute Y of a block's top = prefix sum of preceding heights.
    float prefixY(const Block* b) const {
        if (!b || !b->node) return 0.0f;
        auto* node = static_cast<BlockNode*>(b->node);
        int64_t sum = node->leftDelta.fixed;
        const BlockNode* x = node;
        while (x != _root && x != BlockNode::SENTINEL) {
            const BlockNode* p = x->parent;
            if (p == BlockNode::SENTINEL) break;
            if (p->right == x) sum += p->leftDelta.fixed + p->selfDelta.fixed;
            x = p;
        }
        return (float)sum / (float)BlockDelta::kUnit;
    }

    // Block whose Y range contains `y` (nullptr when outside).
    Block* blockAtY(float y) const {
        if (_root == nullptr || _root == BlockNode::SENTINEL) return nullptr;
        int64_t target = (int64_t)std::llround(y * (float)BlockDelta::kUnit);
        const BlockNode* x = _root;
        int64_t leftSum = 0;
        while (x != BlockNode::SENTINEL) {
            int64_t nodeStart = leftSum + x->leftDelta.fixed;
            if (target < nodeStart) {
                x = x->left;
            } else if (target < nodeStart + x->selfDelta.fixed) {
                return x->customData;
            } else {
                leftSum = nodeStart + x->selfDelta.fixed;
                x = x->right;
            }
        }
        return nullptr;
    }

private:
    static void destroySubtree(BlockNode* n) {
        if (!n || n == BlockNode::SENTINEL) return;
        destroySubtree(n->left);
        destroySubtree(n->right);
        delete n;
    }
    BlockNode* _root = nullptr;
    BlockNode* _rightmost = nullptr;
    int64_t    _totalFixed = 0;
};

#endif // PRETTYTEXT_MARKDOWN_BLOCK_LAYOUT_H

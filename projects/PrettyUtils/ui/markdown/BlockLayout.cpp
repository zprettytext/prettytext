#include "BlockLayout.h"

// The RB tree's SENTINEL is a template static member that needs an explicit
// definition per instantiation (EditorRBTree.cpp defines the text buffer's).
// This one is for RBTreeNode<BlockDelta, Block*>.
static BlockNode g_blockSentinel(BlockDelta(), RB_BLACK);
BlockNode* BlockNode::SENTINEL = &g_blockSentinel;

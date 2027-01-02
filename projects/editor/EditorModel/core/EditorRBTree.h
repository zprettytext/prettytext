#pragma once
#include "editor\EditorModel\textbuffer\TextBlock.h"

using EditorRBTreeData  = editor_model::TextBlock;
using EditorRBTreeDelta = editor_model::TextBlockDelta;
using EditorRBTreeNode  = RBTreeNode<EditorRBTreeDelta, EditorRBTreeData>;
class EDITOR_MODEL_EXPORT EditorRBTree
{
public:
  EditorRBTreeNode *InsertRight(EditorRBTreeNode *node, const EditorRBTreeDelta &selfData,
    const EditorRBTreeData &nodeData);

  EditorRBTreeNode *InsertLeft(EditorRBTreeNode *node, const EditorRBTreeDelta &selfData,
    const EditorRBTreeData &nodeData);

  EditorRBTreeNode *InsertRight(EditorRBTreeNode *node,EditorRBTreeNode *insertNode);
  EditorRBTreeNode *InsertLeft(EditorRBTreeNode *node,EditorRBTreeNode *insertNode);

  void iterate(const std::function<bool(EditorRBTreeNode *)> &cb) { _root->iterate(cb); }
  void Delete(EditorRBTreeNode *node) { _root->rbDelete(_root, node); }

  int getOffsetAt(int line);
  bool IsValid();
  void Reset();
  void UpdateTreeMetadata(EditorRBTreeNode* x, const EditorRBTreeDelta& delta);
protected:
  EditorRBTreeNode *_root = EditorRBTreeNode::SENTINEL;
};

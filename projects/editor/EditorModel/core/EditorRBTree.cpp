#include "stdafx.h"
#include "EditorRBTree.h"

static EditorRBTreeNode sentinel(EditorRBTreeDelta(), RB_BLACK);
EditorRBTreeNode *EditorRBTreeNode::SENTINEL = &sentinel;

EditorRBTreeNode *EditorRBTree::InsertRight(EditorRBTreeNode *node, const EditorRBTreeDelta &selfData,
  const EditorRBTreeData &nodeData)
{
  auto insertNode        = new EditorRBTreeNode(selfData);
  insertNode->customData = nodeData;
  return InsertRight(node, insertNode);
 
}

EditorRBTreeNode *EditorRBTree::InsertLeft(EditorRBTreeNode *node, const EditorRBTreeDelta &selfData,
  const EditorRBTreeData &nodeData)
{
  auto insertNode        = new EditorRBTreeNode(selfData);
  insertNode->customData = nodeData;
  return InsertLeft(node, insertNode);
}

EditorRBTreeNode* EditorRBTree::InsertRight(EditorRBTreeNode* node, EditorRBTreeNode* insertNode)
{
  if (node == nullptr) {
    node = _root;
  }
  node->rbInsertRight(_root, insertNode);
  return insertNode;
}

EditorRBTreeNode* EditorRBTree::InsertLeft(EditorRBTreeNode* node, EditorRBTreeNode* insertNode)
{
  if (node == nullptr) {
    node = _root;
  }
  node->rbInsertLeft(_root, insertNode);
  return insertNode;
}

int EditorRBTree::getOffsetAt(int line)
{
  int leftLen = 0;
  auto x      = _root;

  while (true) {
    if (x == RBTreeNode<EditorRBTreeDelta, EditorRBTreeData>::SENTINEL) {
      return -1;
    }
    if (x->leftDelta.GetLines() > line) {
      x = x->left;
    } else if (x->leftDelta.GetLines() + x->selfDelta.GetLines() > line) {
      // leftLen += x->leftDelta.GetX();
      // return leftLen;
      break;
    } else {
      // leftLen += x->size_left + x->piece->_length;
      line -= x->leftDelta.GetLines() + x->selfDelta.GetLines();
      x = x->right;
    }
  }
  return x->customData.index;
}

bool EditorRBTree::IsValid() 
{
  return _root != EditorRBTreeNode::SENTINEL;
}

void EditorRBTree::Reset()
{
  _root = EditorRBTreeNode::SENTINEL;
}

void EditorRBTree::UpdateTreeMetadata(EditorRBTreeNode *x, const EditorRBTreeDelta &delta)
{
  _root->updateTreeMetadata(_root, x, delta);
}

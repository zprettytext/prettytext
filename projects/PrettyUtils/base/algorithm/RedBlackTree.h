#pragma once
#include <functional>
#ifndef RB_BLACK
#define RB_BLACK 0
#endif
#ifndef RB_RED
#define RB_RED   1
#endif

template <class T,class P>
class RBTreeNode
{
public:
  T leftDelta;
  T selfDelta;
  P customData;
  int color;
  RBTreeNode *parent = nullptr;
  RBTreeNode *right = nullptr;
  RBTreeNode *left = nullptr;
public:
  static RBTreeNode *SENTINEL;
  RBTreeNode(const T &sselfDelta,int color = RB_RED):selfDelta(sselfDelta)
  {
    this->color  = color;
    this->parent = this;
    this->right  = this;
    this->left   = this;
  }

  RBTreeNode(int color = RB_RED)
  {
    this->color  = color;
    this->parent = this;
    this->right  = this;
    this->left   = this;
  }

  RBTreeNode *next()
  {
    if (right != SENTINEL) {
      return leftest(right);
    }

    auto node = this;

    while (node->parent != SENTINEL) {
      if (node->parent->left == node) {
        break;
      }

      node = node->parent;
    }

    if (node->parent == SENTINEL) {
      return SENTINEL;
    } else {
      return node->parent;
    }
  }

  RBTreeNode *prev()
  {
    if (left != SENTINEL) {
      return righttest(left);
    }

    auto node = this;

    while (node->parent != SENTINEL) {
      if (node->parent->right == node) {
        break;
      }

      node = node->parent;
    }

    if (node->parent == SENTINEL) {
      return SENTINEL;
    } else {
      return node->parent;
    }
  }

  RBTreeNode *leftest(RBTreeNode *node)
  {
    while (node->left != SENTINEL) {
      node = node->left;
    }
    return node;
  }

  RBTreeNode *righttest(RBTreeNode *node)
  {
    while (node->right != SENTINEL) {
      node = node->right;
    }
    return node;
  }

  T calculateDelta(RBTreeNode *node)
  {
    if (node == SENTINEL) {
      return T();
    }

    return node->leftDelta + node->selfDelta + calculateDelta(node->right);
  }


  void detach()
  {
    this->parent = nullptr;
    this->left   = nullptr;
    this->right  = nullptr;
  }

  void resetSentinel() { SENTINEL->parent = SENTINEL; }

  void leftRotate(RBTreeNode *&tree, RBTreeNode *x)
  {
    auto y = x->right;

    // fix size_left
    y->leftDelta += x->leftDelta + x->selfDelta;
    x->right = y->left;

    if (y->left != SENTINEL) {
      y->left->parent = x;
    }
    y->parent = x->parent;
    if (x->parent == SENTINEL) {
      tree = y;
    } else if (x->parent->left == x) {
      x->parent->left = y;
    } else {
      x->parent->right = y;
    }
    y->left   = x;
    x->parent = y;
  }

  void rightRotate(RBTreeNode *&tree, RBTreeNode *y)
  {
    auto x  = y->left;
    y->left = x->right;
    if (x->right != SENTINEL) {
      x->right->parent = y;
    }
    x->parent = y->parent;
    y->leftDelta -= x->leftDelta + x->selfDelta;

    if (y->parent == SENTINEL) {
      tree = x;
    } else if (y == y->parent->right) {
      y->parent->right = x;
    } else {
      y->parent->left = x;
    }

    x->right  = y;
    y->parent = x;
  }

  void rbDelete(RBTreeNode *&tree, RBTreeNode *z)
  {
    RBTreeNode *x = nullptr;
    RBTreeNode *y = nullptr;

    if (z->left == SENTINEL) {
      y = z;
      x = y->right;
    } else if (z->right == SENTINEL) {
      y = z;
      x = y->left;
    } else {
      y = leftest(z->right);
      x = y->right;
    }

    if (y == tree) {
      tree = x;

      // if x is null, we are removing the only node
      x->color = RB_BLACK;
      z->detach();
      resetSentinel();
      tree->parent = SENTINEL;

      return;
    }

    auto yWasRed = (y->color == RB_RED);

    if (y == y->parent->left) {
      y->parent->left = x;
    } else {
      y->parent->right = x;
    }

    if (y == z) {
      x->parent = y->parent;
      recomputeTreeMetadata(tree, x);
    } else {
      if (y->parent == z) {
        x->parent = y;
      } else {
        x->parent = y->parent;
      }

      // as we make changes to x's hierarchy, update size_left of subtree first
      recomputeTreeMetadata(tree, x);

      y->left   = z->left;
      y->right  = z->right;
      y->parent = z->parent;
      y->color  = z->color;

      if (z == tree) {
        tree = y;
      } else {
        if (z == z->parent->left) {
          z->parent->left = y;
        } else {
          z->parent->right = y;
        }
      }

      if (y->left != SENTINEL) {
        y->left->parent = y;
      }
      if (y->right != SENTINEL) {
        y->right->parent = y;
      }
      // update metadata
      // we replace z with y, so in this sub tree, the length change is z.item.length
      y->leftDelta = z->leftDelta;
      recomputeTreeMetadata(tree, y);
    }

    z->detach();

    if (x->parent->left == x) {
      auto newSizeLeft = calculateDelta(x);
      if (newSizeLeft != x->parent->leftDelta) {
        auto delta           = newSizeLeft - x->parent->leftDelta;
        x->parent->leftDelta = newSizeLeft;
        updateTreeMetadata(tree, x->parent, delta,false);
      }
    }

    recomputeTreeMetadata(tree, x->parent);

    if (yWasRed) {
      resetSentinel();
      return;
    }

    // RB-DELETE-FIXUP
    RBTreeNode *w = nullptr;
    while (x != tree && x->color == RB_BLACK) {
      if (x == x->parent->left) {
        w = x->parent->right;

        if (w->color == RB_RED) {
          w->color         = RB_BLACK;
          x->parent->color = RB_RED;
          leftRotate(tree, x->parent);
          w = x->parent->right;
        }

        if (w->left->color == RB_BLACK && w->right->color == RB_BLACK) {
          w->color = RB_RED;
          x        = x->parent;
        } else {
          if (w->right->color == RB_BLACK) {
            w->left->color = RB_BLACK;
            w->color       = RB_RED;
            rightRotate(tree, w);
            w = x->parent->right;
          }

          w->color         = x->parent->color;
          x->parent->color = RB_BLACK;
          w->right->color  = RB_BLACK;
          leftRotate(tree, x->parent);
          x = tree;
        }
      } else {
        w = x->parent->left;

        if (w->color == RB_RED) {
          w->color         = RB_BLACK;
          x->parent->color = RB_RED;
          rightRotate(tree, x->parent);
          w = x->parent->left;
        }

        if (w->left->color == RB_BLACK && w->right->color == RB_BLACK) {
          w->color = RB_RED;
          x        = x->parent;

        } else {
          if (w->left->color == RB_BLACK) {
            w->right->color = RB_BLACK;
            w->color        = RB_RED;
            leftRotate(tree, w);
            w = x->parent->left;
          }

          w->color         = x->parent->color;
          x->parent->color = RB_BLACK;
          w->left->color   = RB_BLACK;
          rightRotate(tree, x->parent);
          x = tree;
        }
      }
    }
    x->color = RB_BLACK;
    resetSentinel();
  }

  void fixInsert(RBTreeNode *&tree, RBTreeNode *x)
  {
    recomputeTreeMetadata(tree, x);

    while (x != tree && x->parent->color == RB_RED) {
      if (x->parent == x->parent->parent->left) {
        const auto y = x->parent->parent->right;

        if (y->color == RB_RED) {
          x->parent->color         = RB_BLACK;
          y->color                 = RB_BLACK;
          x->parent->parent->color = RB_RED;
          x                        = x->parent->parent;
        } else {
          if (x == x->parent->right) {
            x = x->parent;
            leftRotate(tree, x);
          }

          x->parent->color         = RB_BLACK;
          x->parent->parent->color = RB_RED;
          rightRotate(tree, x->parent->parent);
        }
      } else {
        const auto y = x->parent->parent->left;

        if (y->color == RB_RED) {
          x->parent->color         = RB_BLACK;
          y->color                 = RB_BLACK;
          x->parent->parent->color = RB_RED;
          x                        = x->parent->parent;
        } else {
          if (x == x->parent->left) {
            x = x->parent;
            rightRotate(tree, x);
          }
          x->parent->color         = RB_BLACK;
          x->parent->parent->color = RB_RED;
          leftRotate(tree, x->parent->parent);
        }
      }
    }

    tree->color = RB_BLACK;
  }

  void updateTreeMetadata(const RBTreeNode *tree, RBTreeNode *x, const T &delta,bool upSelf = true)
  {
    // node length change or line feed count change
    if (upSelf)
    {
       x->selfDelta += delta;
    }
   
    while (x != tree && x != SENTINEL) {
      if (x->parent->left == x) {
        x->parent->leftDelta += delta;
      }

      x = x->parent;
    }
  }

  void recomputeTreeMetadata(const RBTreeNode *tree, RBTreeNode *x)
  {
    if (x == tree) {
      return;
    }

    // go upwards till the node whose left subtree is changed.
    while (x != tree && x == x->parent->right) {
      x = x->parent;
    }

    if (x == tree) {
      // well, it means we add a node to the end (inorder)
      return;
    }

    // x is the node whose right subtree is changed.
    x = x->parent;

    T delta = calculateDelta(x->left) - x->leftDelta;
    x->leftDelta += delta;


    // go upwards till root. O(logN)
    while (x != tree && (!delta.IsZero())) {
      if (x->parent->left == x) {
        x->parent->leftDelta += delta;
      }

      x = x->parent;
    }
  }

  /**
   *      node              node
   *     /  \              /  \
   *    a   b    <----   a    b
   *                         /
   *                        z
   */
  RBTreeNode *rbInsertRight(RBTreeNode *&tree, RBTreeNode *z)
  {
    /*auto z       = new TreeNode(nullptr, RB_RED);*/
    z->left      = SENTINEL;
    z->right     = SENTINEL;
    z->parent    = SENTINEL;
  

    if (tree == SENTINEL) {
      tree     = z;
      z->color = RB_BLACK;
    } else if (right == SENTINEL) {
      right = z;
      z->parent   = this;
    } else {
      auto nextNode  = leftest(right);
      nextNode->left = z;
      z->parent      = nextNode;
    }
    fixInsert(tree, z);
    return z;
  }

  /**
   *      node              node
   *     /  \              /  \
   *    a   b     ---->   a    b
   *                       \
   *                        z
   */
  RBTreeNode *rbInsertLeft(RBTreeNode *&tree,RBTreeNode *z)
  {
    /* auto z       = new TreeNode(nullptr, RB_RED);*/
    z->left      = SENTINEL;
    z->right     = SENTINEL;
    z->parent    = SENTINEL;


    if (tree == SENTINEL) {
      tree     = z;
      z->color = RB_BLACK;
    } else if (left == SENTINEL) {
      left = z;
      z->parent  = this;
    } else {
      auto prevNode   = righttest(left);
      prevNode->right = z;
      z->parent       = prevNode;
    }

    fixInsert(tree, z);
    return z;
  }

  bool iterate(const std::function<bool(RBTreeNode *)> &cb)
  {
    if (this == SENTINEL) {
      return true;
    }

    auto leftRet = left->iterate(cb);
    if (!leftRet) {
      return leftRet;
    }

    return cb(this) && right->iterate(cb);
  }
};
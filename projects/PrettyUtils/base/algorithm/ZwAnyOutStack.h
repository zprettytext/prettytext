#pragma once
#include <vector>
#include <algorithm>
#include <assert.h>

template<typename T>
class ZwAnyOutStack
{
public:
    ZwAnyOutStack() {}
    ~ZwAnyOutStack() {}

    void Push(const T& val)
    {
        _stack.push_back(val);
    }

    void Pop()
    {
        if (!_stack.empty())
        {
            _stack.pop_back();
        }
    }

    T& Top()
    {
        assert(!_stack.empty());
        return _stack.back();
    }
    
    const T& Top() const
    {
        assert(!_stack.empty());
        return _stack.back();
    }

    bool IsEmpty() const
    {
        return _stack.empty();
    }

    size_t Size() const
    {
        return _stack.size();
    }

    // Remove specific element from the stack (searches from top to bottom usually, 
    // but order for 'remove' implies just finding the element)
    bool Remove(const T& val)
    {
        // Search from back to front? Or front to back? 
        // Typically stacks are LIFO. If duplicates exist, maybe remove the most recently added?
        // Let's standard find (front to back) or reverse_find?
        // "Pop any element" - usually implies a specific instance.
        // I will use standard find for simplicity unless specified. 
        // Actually, searching from end (top) makes more sense for a stack if duplicates exist (LIFO).
        
        for (auto it = _stack.rbegin(); it != _stack.rend(); ++it)
        {
            if (*it == val)
            {
                _stack.erase(std::next(it).base());
                return true;
            }
        }
        return false;
    }

    // Remove element at specific index (0 is bottom)
    void RemoveAt(size_t index)
    {
        if (index < _stack.size())
        {
            _stack.erase(_stack.begin() + index);
        }
    }

    void Clear()
    {
        _stack.clear();
    }

    // Helper to access underlying container if needed
    const std::vector<T>& GetContainer() const { return _stack; }

private:
    std::vector<T> _stack;
};

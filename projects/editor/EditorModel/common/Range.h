#pragma  once
#include "LineCol.h"

namespace editor_model {
class Range
{
public:
  Range()   = default;
  ~Range()  = default;
  Range(const LineCol &start,const LineCol &end)
  {
    _start = start;
    _end   = end;
  }

  const LineCol &Start() const { return _start; }
  const LineCol &End()  const { return _end; }

  int StartLine() { return _start.GetLine(); }
  int EndLine() { return _end.GetLine(); }

  int StartCol() { return _start.GetCol(); }
  int EndCol() { return _end.GetCol(); }
  

  Range(int line1,int col1,int line2,int col2)
  {
    LineCol p1(line1, col1);
    LineCol p2(line2, col2);
    if (p1 <= p2) {
      _start = p1;
      _end   = p2;
    } else {
      _start = p2;
      _end   = p1;
    }
  }

  bool IsEmpty() const
  {
    return _start == _end;
  }

  bool ContainsLineCol(const LineCol &lineCol)
  {
    if (lineCol < _start) {
      return false;
    }
    if (lineCol > _end) {
      return false;
    }

    return true;
  }

  bool ContainsRange(const Range &range)
  {
    if (range._start < _start) {
      return false;
    }

    if (range._end  > _end) {
      return false;
    }

    return true;
  }

  bool StrictContainsRange(const Range &range)
  {
    if (range._start <= _start) {
      return false;
    }

    if (range._end >= _end) {
      return false;
    }

    return true;
  }

  void PlusRange(const Range &range)
  {
    if (range._start < _start) {
      _start = range._start;
    }

    if (range._end > _end) {
      _end = range._end;
    }
  }

  void IntersectRanges(const Range &range)
  {
    if (range._start > _start) {
      _start = range._start;
    }

    if (range._end < _end) {
      _end = range._end;
    }
  }

  int CompareRangesUsingStarts(const Range &range) 
  { 
    return _start.Compare(range._start);
  }

  int CompareRangesUsingEnds(const Range &range) 
  {
    return _end.Compare(range._end);
  }

   bool SpansMultipleLines() 
   {
     return _start.GetLine() == _end.GetLine();
   }

   bool AreIntersectingOrTouching(const Range &range)
   {
     if (range._end > _start) {
       return false;
     }

     if (range._start < _end) {
       return false;
     }

     return true;
   }

   bool AreIntersecting(const Range &range)
   {
     if (range._end >= _start) {
       return false;
     }

     if (range._start <= _end) {
       return false;
     }

     return true;
   }

private:
  LineCol _start;
  LineCol _end;
};

}

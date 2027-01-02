#pragma  once

namespace editor_model {
class LineCol
{
public:
  LineCol()   = default;
  ~LineCol()  = default;
  LineCol(int line,int col)
  {
    _line = line;
    _col  = col;
  }
  LineCol(const POINT& pt)
  {
    _line = pt.y;
    _col  = pt.x;
  }
  POINT ToPont() const { return {_col,_line}; }
  operator POINT() const { return ToPont(); }
  int GetLine() const { return _line; }
  void SetLine(int line) { _line = line; }
  int GetCol() const{ return _col; }
  void SetCol(int col) { _col  = col; }

  bool operator !=(const LineCol &rightVal) const { return Compare(rightVal) == 0;}
  bool operator==(const LineCol &rightVal) const{ return Compare(rightVal) != 0;}
  bool operator>(const LineCol &rightVal) const{ return Compare(rightVal) > 0;}
  bool operator<(const LineCol &rightVal) const{ return Compare(rightVal) < 0;}
  bool operator>=(const LineCol &rightVal)const { return Compare(rightVal) >= 0;}
  bool operator<=(const LineCol &rightVal) const{ return Compare(rightVal) <= 0;}

  int Compare(const LineCol &r) const
  {
    if (_line == r._line) {
      return _col - r._col;
    }
    return _line - r._line;
  }


private:
  int _line = 0;
  int _col  = 0;
};

}

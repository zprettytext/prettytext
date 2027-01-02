#pragma once
#include <stdio.h>
#include <windowsx.h>
/////////////////////////////////////////////////////////////////////////////
// Classes declared in this file

 class ZwSize;
 class ZwPoint;
 class ZwRect;

/////////////////////////////////////////////////////////////////////////////
// ZwSize - An extent, similar to Windows SIZE structure.

class ZwSize : public tagSIZE
{
public:

// Constructors
	// construct an uninitialized size
	ZwSize(){};
	// create from two integers
	ZwSize(int initCX, int initCY) 
	{
		cx = initCX; cy = initCY;
	}
	// create from another size
	ZwSize(SIZE initSize) 
	{
		 *(SIZE*)this = initSize;
	}
	// create from a point
	ZwSize(POINT initPt) 
	{
		 *(POINT*)this = initPt;
	}
	// create from a DWORD: cx = LOWORD(dw) cy = HIWORD(dw)
	ZwSize(DWORD dwSize)
	{
		cx = (short)LOWORD(dwSize);
		cy = (short)HIWORD(dwSize);
	}

// Operations
	BOOL operator==(SIZE size) const 
	{
		return (cx == size.cx && cy == size.cy);
	}

	BOOL operator!=(SIZE size) const 
	{
		return (cx != size.cx || cy != size.cy); 
	}
	void operator+=(SIZE size) 
	{
		cx += size.cx; cy += size.cy;
	}
	void operator-=(SIZE size) 
	{
		cx -= size.cx; cy -= size.cy;
	}
	void SetSize(int CX, int CY) 
	{
		cx = CX; cy = CY; 
	}

//// Operators returning ZwSize values
//	ZwSize operator+(SIZE size) const
//	{
//		return ZwSize(cx + size.cx, cy + size.cy);
//	}
//	ZwSize operator-(SIZE size) const 
//	{
//		return ZwSize(cx - size.cx, cy - size.cy); 
//	}
//	ZwSize operator-() const 
//	{
//		return ZwSize(-cx, -cy); 
//	}
//
//// Operators returning ZwPoint values
//	ZwPoint operator+(POINT point) const 
//	{
//		return ZwPoint(cx + point.x, cy + point.y);
//	}
//	ZwPoint operator-(POINT point) const 
//	{
//		return ZwPoint(cx - point.x, cy - point.y); 
//	}
//
//// Operators returning ZwRect values
//	ZwRect operator+(const RECT* lpRect) const
//	{
//		return ZwRect(lpRect) + *this;
//	}
//	ZwRect operator-(const RECT* lpRect) const 
//	{
//		return ZwRect(lpRect) - *this; 
//	}
};

/////////////////////////////////////////////////////////////////////////////
// ZwPoint - A 2-D point, similar to Windows POINT structure.

class PRETTYTEXT_CLASS ZwPoint : public tagPOINT
{
public:
// Constructors

	// create an uninitialized point
	ZwPoint(){x = 0; y = 0;};
	// create from two integers
	ZwPoint(int initX, int initY) 
	{
		x = initX; y = initY;
	}
	// create from another point
	ZwPoint(POINT initPt) 
	{
		 *(POINT*)this = initPt;
	}
	// create from a size
	ZwPoint(SIZE initSize) 
	{
		*(SIZE*)this = initSize;
	}
	// create from an LPARAM: x = LOWORD(dw) y = HIWORD(dw)
	ZwPoint(LPARAM dwPoint) 
	{
		x = (short)GET_X_LPARAM(dwPoint);
		y = (short)GET_Y_LPARAM(dwPoint);
	}


// Operations

// translate the point
	void Offset(int xOffset, int yOffset) 
	{
		x += xOffset; y += yOffset;
	}
	void Offset(POINT point)
	{
		x += point.x; y += point.y;
	}
	void Offset(SIZE size) 
	{
		x += size.cx; y += size.cy; 
	}
	void SetPoint(int X, int Y) 
	{
		x = X; y = Y;
	}

	BOOL operator==(POINT point) const 
	{
		return (x == point.x && y == point.y);
	}
	BOOL operator!=(POINT point) const 
	{
		return (x != point.x || y != point.y);
	}
	void operator+=(SIZE size) 
	{
		x += size.cx; y += size.cy;
	}
	void operator-=(SIZE size) 
	{
		x -= size.cx; y -= size.cy;
	}
	void operator+=(POINT point) 
	{
		x += point.x; y += point.y; 
	}
	void operator-=(POINT point) 
	{
		x -= point.x; y -= point.y;
	}

//// Operators returning ZwPoint values
//	ZwPoint operator+(SIZE size) const 
//	{
//		 return ZwPoint(x + size.cx, y + size.cy); 
//	}
//	ZwPoint operator-(SIZE size) const 
//	{
//		return ZwPoint(x - size.cx, y - size.cy);
//	}
//	ZwPoint operator-() const 
//	{
//		return ZwPoint(-x, -y)
//	}
//	ZwPoint operator+(POINT point) const 
//	{
//		return ZwPoint(x + point.x, y + point.y);
//	}
//
//// Operators returning ZwSize values
//	ZwSize operator-(POINT point) const 
//	{
//		return ZwSize(x - point.x, y - point.y); 
//	}
//
//// Operators returning ZwRect values
//	ZwRect operator+(const RECT* lpRect) const 
//	{
//		return ZwRect(lpRect) + *this;
//	}
//	ZwRect operator-(const RECT* lpRect) const
//	{
//		return ZwRect(lpRect) - *this; 
//	}
};

/////////////////////////////////////////////////////////////////////////////
// ZwRect - A 2-D rectangle, similar to Windows RECT structure.

class PRETTYTEXT_CLASS ZwRect : public tagRECT
{
// Constructors
public:
	// uninitialized rectangle
	ZwRect();
	// from left, top, right, and bottom
	ZwRect(int l, int t, int r, int b);
	// copy constructor
	ZwRect(const RECT& srZwRect);
	// from a pointer to another rect
	ZwRect(LPCRECT lpSrZwRect);
	// from a point and size
	ZwRect(POINT point, SIZE size);
	// from two points
	ZwRect(POINT topLeft, POINT bottomRight);

// Attributes (in addition to RECT members)

	// retrieves the width
	int Width() const;
	// returns the height
	int Height() const;
	// returns the size
	ZwSize Size() const;
	// reference to the top-left point
	ZwPoint& TopLeft();
	// reference to the bottom-right point
	ZwPoint& BottomRight() ;
	// const reference to the top-left point
	const ZwPoint& TopLeft() const ;
	// const reference to the bottom-right point
	const ZwPoint& BottomRight() const;
	// the geometric center point of the rectangle
	ZwPoint CenterPoint() const;
	// swap the left and right
	void SwapLeftRight();
	static void WINAPI SwapLeftRight(LPRECT lpRect);

	// convert between ZwRect and LPRECT/LPCRECT (no need for &)
	operator LPRECT();
	operator LPCRECT() const;

	// returns TRUE if rectangle has no area
	BOOL IsRectEmpty() const ;
	// returns TRUE if rectangle is at (0,0) and has no area
	BOOL IsRectNull() const ;
	// returns TRUE if point is within rectangle
	BOOL PtInRect(POINT point) const ;

// Operations

	// set rectangle from left, top, right, and bottom
	void SetRect(int x1, int y1, int x2, int y2) ;
	void SetRect(POINT topLeft, POINT bottomRight) ;
	// empty the rectangle
	void SetRectEmpty() ;
	// copy from another rectangle
	void CopyRect(LPCRECT lpSrZwRect) ;
	// TRUE if exactly the same as another rectangle
	BOOL EqualRect(LPCRECT lpRect) const ;

	// Inflate rectangle's width and height by
	// x units to the left and right ends of the rectangle
	// and y units to the top and bottom.
	void InflateRect(int x, int y) ;
	// Inflate rectangle's width and height by
	// size.cx units to the left and right ends of the rectangle
	// and size.cy units to the top and bottom.
	void InflateRect(SIZE size) ;
	// Inflate rectangle's width and height by moving individual sides.
	// Left side is moved to the left, right side is moved to the right,
	// top is moved up and bottom is moved down.
	void InflateRect(LPCRECT lpRect) ;
	void InflateRect(int l, int t, int r, int b) ;

	// deflate the rectangle's width and height without
	// moving its top or left
	void DeflateRect(int x, int y) ;
	void DeflateRect(SIZE size) ;
	void DeflateRect(LPCRECT lpRect) ;
	void DeflateRect(int l, int t, int r, int b) ;

	// translate the rectangle by moving its top and left
	void OffsetRect(int x, int y) ;
	void OffsetRect(SIZE size) ;
	void OffsetRect(POINT point) ;
	void NormalizeRect() ;

	// absolute position of rectangle
	void MoveToY(int y) ;
	void MoveToX(int x) ;
	void MoveToXY(int x, int y) ;
	void MoveToXY(POINT point) ;

	// set this rectangle to intersection of two others
	BOOL IntersectRect(LPCRECT lpRect1, LPCRECT lpRect2) ;

	// set this rectangle to bounding union of two others
	BOOL UnionRect(LPCRECT lpRect1, LPCRECT lpRect2) ;

	// set this rectangle to minimum of two others
	BOOL SubtractRect(LPCRECT lpRectSrc1, LPCRECT lpRectSrc2) ;

// Additional Operations
	void operator=(const RECT& srZwRect) ;
	BOOL operator==(const RECT& rect) const ;
	BOOL operator!=(const RECT& rect) const ;
	void operator+=(POINT point) ;
	void operator+=(SIZE size) ;
	void operator+=(LPCRECT lpRect) ;
	void operator-=(POINT point) ;
	void operator-=(SIZE size) ;
	void operator-=(LPCRECT lpRect) ;
	void operator&=(const RECT& rect) ;
	void operator|=(const RECT& rect) ;

// Operators returning ZwRect values
	ZwRect operator+(POINT point) const ;
	ZwRect operator-(POINT point) const ;
	ZwRect operator+(LPCRECT lpRect) const ;
	ZwRect operator+(SIZE size) const ;
	ZwRect operator-(SIZE size) const ;
	ZwRect operator-(LPCRECT lpRect) const ;
	ZwRect operator&(const RECT& rect2) const ;
	ZwRect operator|(const RECT& rect2) const ;
	ZwRect MulDiv(int nMultiplier, int nDivisor) const ;

  inline ZwRect GetIntersect(LPCRECT lpRect)
  {
    ZwRect rcRet(*lpRect);

    if (left > rcRet.left) rcRet.left = left;
    if (top  > rcRet.top) rcRet.top = top;
    if (right < rcRet.right) rcRet.right = right;
    if (bottom < rcRet.bottom) rcRet.bottom = bottom;
 
    return rcRet;
  }
  
  void Print()
  {
    printf("l:%d,t:%d,w:%d,h:%d\n",left,top,Width(),Height());
  }
};






// ZwRect
inline ZwRect::ZwRect() 
{ left = 0; top = 0; right = 0; bottom = 0;}
inline ZwRect::ZwRect(int l, int t, int r, int b) 
{ left = l; top = t; right = r; bottom = b; }
inline ZwRect::ZwRect(const RECT& srZwRect) 
{ ::CopyRect(this, &srZwRect); }
inline ZwRect::ZwRect(LPCRECT lpSrZwRect) 
{ ::CopyRect(this, lpSrZwRect); }
inline ZwRect::ZwRect(POINT point, SIZE size) 
{ right = (left = point.x) + size.cx; bottom = (top = point.y) + size.cy; }
inline ZwRect::ZwRect(POINT topLeft, POINT bottomRight) 
{ left = topLeft.x; top = topLeft.y;
right = bottomRight.x; bottom = bottomRight.y; }
inline int ZwRect::Width() const 
{ return right - left; }
inline int ZwRect::Height() const 
{ return bottom - top; }
inline ZwSize ZwRect::Size() const 
{ return ZwSize(right - left, bottom - top); }
inline ZwPoint& ZwRect::TopLeft() 
{ return *((ZwPoint*)this); }
inline ZwPoint& ZwRect::BottomRight() 
{ return *((ZwPoint*)this+1); }
inline const ZwPoint& ZwRect::TopLeft() const 
{ return *((ZwPoint*)this); }
inline const ZwPoint& ZwRect::BottomRight() const 
{ return *((ZwPoint*)this+1); }
inline ZwPoint ZwRect::CenterPoint() const 
{ return ZwPoint((left+right)/2, (top+bottom)/2); }
inline void ZwRect::SwapLeftRight() 
{ SwapLeftRight(LPRECT(this)); }
inline void WINAPI ZwRect::SwapLeftRight(LPRECT lpRect) 
{ LONG temp = lpRect->left; lpRect->left = lpRect->right; lpRect->right = temp; }
inline ZwRect::operator LPRECT() 
{ return this; }
inline ZwRect::operator LPCRECT() const 
{ return this; }
inline BOOL ZwRect::IsRectEmpty() const 
{ return ::IsRectEmpty(this); }
inline BOOL ZwRect::IsRectNull() const 
{ return (left == 0 && right == 0 && top == 0 && bottom == 0); }
inline BOOL ZwRect::PtInRect(POINT point) const 
{ return ::PtInRect(this, point); }
inline void ZwRect::SetRect(int x1, int y1, int x2, int y2) 
{ ::SetRect(this, x1, y1, x2, y2); }
inline void ZwRect::SetRect(POINT topLeft, POINT bottomRight) 
{ ::SetRect(this, topLeft.x, topLeft.y, bottomRight.x, bottomRight.y); }
inline void ZwRect::SetRectEmpty() 
{ ::SetRectEmpty(this); }
inline void ZwRect::CopyRect(LPCRECT lpSrZwRect) 
{ ::CopyRect(this, lpSrZwRect); }
inline BOOL ZwRect::EqualRect(LPCRECT lpRect) const 
{ return ::EqualRect(this, lpRect); }
inline void ZwRect::InflateRect(int x, int y) 
{ ::InflateRect(this, x, y); }
inline void ZwRect::InflateRect(SIZE size) 
{ ::InflateRect(this, size.cx, size.cy); }
inline void ZwRect::DeflateRect(int x, int y) 
{ ::InflateRect(this, -x, -y); }
inline void ZwRect::DeflateRect(SIZE size) 
{ ::InflateRect(this, -size.cx, -size.cy); }
inline void ZwRect::OffsetRect(int x, int y) 
{ ::OffsetRect(this, x, y); }
inline void ZwRect::OffsetRect(POINT point) 
{ ::OffsetRect(this, point.x, point.y); }
inline void ZwRect::OffsetRect(SIZE size) 
{ ::OffsetRect(this, size.cx, size.cy); }
inline void ZwRect::MoveToY(int y) 
{ bottom = Height() + y; top = y; }
inline void ZwRect::MoveToX(int x) 
{ right = Width() + x; left = x; }
inline void ZwRect::MoveToXY(int x, int y) 
{ MoveToX(x); MoveToY(y); }
inline void ZwRect::MoveToXY(POINT pt) 
{ MoveToX(pt.x); MoveToY(pt.y); }
inline BOOL ZwRect::IntersectRect(LPCRECT lpRect1, LPCRECT lpRect2) 
{ return ::IntersectRect(this, lpRect1, lpRect2);}
inline BOOL ZwRect::UnionRect(LPCRECT lpRect1, LPCRECT lpRect2) 
{ return ::UnionRect(this, lpRect1, lpRect2); }
inline void ZwRect::operator=(const RECT& srZwRect) 
{ ::CopyRect(this, &srZwRect); }
inline BOOL ZwRect::operator==(const RECT& rect) const 
{ return ::EqualRect(this, &rect); }
inline BOOL ZwRect::operator!=(const RECT& rect) const 
{ return !::EqualRect(this, &rect); }
inline void ZwRect::operator+=(POINT point) 
{ ::OffsetRect(this, point.x, point.y); }
inline void ZwRect::operator+=(SIZE size) 
{ ::OffsetRect(this, size.cx, size.cy); }
inline void ZwRect::operator+=(LPCRECT lpRect) 
{ InflateRect(lpRect); }
inline void ZwRect::operator-=(POINT point) 
{ ::OffsetRect(this, -point.x, -point.y); }
inline void ZwRect::operator-=(SIZE size) 
{ ::OffsetRect(this, -size.cx, -size.cy); }
inline void ZwRect::operator-=(LPCRECT lpRect) 
{ DeflateRect(lpRect); }
inline void ZwRect::operator&=(const RECT& rect) 
{ ::IntersectRect(this, this, &rect); }
inline void ZwRect::operator|=(const RECT& rect) 
{ ::UnionRect(this, this, &rect); }
inline ZwRect ZwRect::operator+(POINT pt) const 
{ ZwRect rect(*this); ::OffsetRect(&rect, pt.x, pt.y); return rect; }
inline ZwRect ZwRect::operator-(POINT pt) const 
{ ZwRect rect(*this); ::OffsetRect(&rect, -pt.x, -pt.y); return rect; }
inline ZwRect ZwRect::operator+(SIZE size) const 
{ ZwRect rect(*this); ::OffsetRect(&rect, size.cx, size.cy); return rect; }
inline ZwRect ZwRect::operator-(SIZE size) const 
{ ZwRect rect(*this); ::OffsetRect(&rect, -size.cx, -size.cy); return rect; }
inline ZwRect ZwRect::operator+(LPCRECT lpRect) const 
{ ZwRect rect(this); rect.InflateRect(lpRect); return rect; }
inline ZwRect ZwRect::operator-(LPCRECT lpRect) const 
{ ZwRect rect(this); rect.DeflateRect(lpRect); return rect; }
inline ZwRect ZwRect::operator&(const RECT& rect2) const 
{ ZwRect rect; ::IntersectRect(&rect, this, &rect2);
return rect; }
inline ZwRect ZwRect::operator|(const RECT& rect2) const 
{ 
  ZwRect rect; 
  ::UnionRect(&rect, this, &rect2);
  return rect;
}
inline BOOL ZwRect::SubtractRect(LPCRECT lpRectSrc1, LPCRECT lpRectSrc2) 
{ return ::SubtractRect(this, lpRectSrc1, lpRectSrc2); }

inline void ZwRect::NormalizeRect() 
{
	int nTemp;
	if (left > right)
	{
		nTemp = left;
		left = right;
		right = nTemp;
	}
	if (top > bottom)
	{
		nTemp = top;
		top = bottom;
		bottom = nTemp;
	}
}

inline void ZwRect::InflateRect(LPCRECT lpRect) 
{
	left -= lpRect->left;		top -= lpRect->top;
	right += lpRect->right;		bottom += lpRect->bottom;
}

inline void ZwRect::InflateRect(int l, int t, int r, int b) 
{
	left -= l;			top -= t;
	right += r;			bottom += b;
}

inline void ZwRect::DeflateRect(LPCRECT lpRect) 
{
	left += lpRect->left;	top += lpRect->top;
	right -= lpRect->right;	bottom -= lpRect->bottom;
}

inline void ZwRect::DeflateRect(int l, int t, int r, int b) 
{
	left += l;		top += t;
	right -= r;		bottom -= b;
}

inline ZwRect ZwRect::MulDiv(int nMultiplier, int nDivisor) const 
{
	return ZwRect(
		::MulDiv(left, nMultiplier, nDivisor),
		::MulDiv(top, nMultiplier, nDivisor),
		::MulDiv(right, nMultiplier, nDivisor),
		::MulDiv(bottom, nMultiplier, nDivisor));
}
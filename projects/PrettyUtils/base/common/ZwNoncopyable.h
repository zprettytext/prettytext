#pragma once
class ZwNoncopyable
{
protected:
	ZwNoncopyable() {}
	~ZwNoncopyable() {}
private: 
	ZwNoncopyable(const ZwNoncopyable&);
	ZwNoncopyable& operator=( const ZwNoncopyable& );
};

#ifndef __ZWSINGLETON__
#define __ZWSINGLETON__
#pragma warning(disable:4275)

template <class T>
class  ZwSingleton : public ZwNoncopyable
{
public:
	static T & SingleInstance() {
		static T t;
		return t;
	}
};
#endif
/*
 *  Author:			chzuping
 *	Email:			chzuping@gmail.com
 *	description:	模拟boost::bind和boost::function
 */
#ifndef __ZWBIND_H__
#define __ZWBIND_H__
#pragma warning(disable:4251)
#ifndef ZWBIND_MALLOC
	#define ZWBIND_MALLOC malloc
#endif
#ifndef ZWBIND_FREE
	#define ZWBIND_FREE free
#endif
typedef std::function<void()> ZwClosure;
namespace ZwBind
{
	class bind_base
	{
	public:
		static void *operator new(size_t size )
		{
			return ZWBIND_MALLOC(size);
		}
		static void operator delete( void *ptr)
		{
			ZWBIND_FREE(ptr);
		}
	};
	template<class ret_type>
	class bind_base0:public bind_base
	{
	public:
		virtual ret_type callfun() = 0;
		ret_type operator()()
		{
			return callfun();
		}
	};
	template<class ret_type, class obj_type>
	class bindobj0 : public bind_base0<ret_type>
	{
	public:
		bindobj0(obj_type* pobject, ret_type (obj_type::*pmemfun)())
		{
			m_pobject = pobject;
			m_pmemfun = pmemfun;
		}
		virtual int callfun()
		{
			return (m_pobject->*m_pmemfun)();
		}
    void set_bindfun(obj_type* pobject, ret_type (obj_type::*pmemfun)())
    {
      m_pobject = pobject;
      m_pmemfun = pmemfun;
    }
   public:
		obj_type* m_pobject;
		ret_type (obj_type::* m_pmemfun)();
	};
	template<class ret_type>
	class bind0 : public bind_base0<ret_type>
	{
	public:
		bind0( ret_type (*pfun)())
		{
			m_pfun = pfun;
		}
		virtual ret_type callfun()
		{
			return m_pfun();
		}
    void set_bindfun(ret_type (*pfun)())
    {
      m_pfun = pfun;
    }
	private:
    void* m_pobject;
		ret_type (*m_pfun)();
	};
	template<class ret_type, class obj_type>
	bindobj0<ret_type,obj_type>* bindfun(obj_type* pclass, ret_type (obj_type::*pmemfun)())
	{
		void *pRet = NULL;
		bindobj0<ret_type,obj_type>* pbind = new bindobj0<ret_type,obj_type>(pclass, pmemfun);
		return pbind;
	}
	template<class ret_type>
	bind0<ret_type>* bindfun(ret_type (*pmemfun)())
	{
		bind0<ret_type>* pbind = new bind0<ret_type>(pmemfun);
		return pbind;
	}
  template<class ret_type, class obj_type>
  void rebindfun(bind_base0<ret_type>* pbindobj,obj_type* pclass, ret_type (obj_type::*pmemfun)())
  {
    bindobj0<ret_type,obj_type>* pbind = static_cast< bindobj0<ret_type,obj_type>* > (pbindobj);
    pbind->set_bindfun(pclass,pmemfun);
  }
  template<class ret_type>
  void rebindfun(bind_base0<ret_type>* pbindobj,ret_type (*pfun)())
  {
    bind0<ret_type>* pbind = static_cast<bind0<ret_type> *> (pbindobj);
    pbind->set_bindfun(pfun);
  }
  template<class ret_type>
  class zwbind0
  {
  public:
    zwbind0()
    {
      m_pbindbase = NULL;
    }
    ~zwbind0()
    {
      reset();
    }
    void reset()
    {
     SAFE_DELETE(m_pbindbase);
    }
    ret_type callfun()
    {
		  /*if (m_pbindbase == NULL)
		  {
        return (ret_type)-1;
		  }*/
		  return m_pbindbase->callfun();
    }
    ret_type quick_callfun()
    {
      return m_pbindbase->callfun();
    }
	bool isbinded()
	{
		return m_pbindbase != NULL;
	}
    ret_type operator()()
    {
      return callfun();
    }
    template<class obj_type>
    void bindfun(obj_type* pclass, ret_type (obj_type::*pmemfun)())
    {
      m_pbindbase = new bindobj0<ret_type,obj_type>(pclass, pmemfun);
    }
    void bindfun(ret_type (*pmemfun)())
    {
      m_pbindbase = new bind0<ret_type>(pmemfun);
    }
    template<class obj_type>
    void rebindfun(obj_type* pclass, ret_type (obj_type::*pmemfun)())
    {
      if (m_pbindbase->m_pobject)
      {
      }
      reset();
      bindfun(pclass,pmemfun);
      
    }
    void rebindfun(ret_type (*pfun)())
    {
      reset();
      bindfun(pfun);
    }
  private:
    bind_base0<ret_type> *m_pbindbase;
  };
#define DECLARE_PARAMS(...) __VA_ARGS__
#define DECLARE_TPYE(...) __VA_ARGS__
#define DECLARE_ARGS(...) __VA_ARGS__
#define DECLARE_VAR(...) __VA_ARGS__

#define  DECLARE_BINDFUN(index, ptype,classparam,args,var) \
template<class ret_type,classparam>\
class bind_base##index\
{\
public:\
	virtual ret_type callfun(args) = 0;\
	ret_type operator()(args)\
	{\
		return callfun(var);\
	}\
};\
template<class ret_type,class obj_type, classparam> \
class bindobj##index:public bind_base##index<ret_type,ptype>\
{\
public:\
bindobj##index(obj_type* pobject, ret_type (obj_type::*pmemfun)(args))\
{\
	m_pobject = pobject;\
	m_pmemfun = pmemfun;\
}\
virtual ret_type callfun(args)\
{\
	return (m_pobject->*m_pmemfun)(var);\
}\
void set_bindfun(obj_type* pobject, ret_type (obj_type::*pmemfun)(args))\
{\
  m_pobject = pobject;\
  m_pmemfun = pmemfun;\
}\
private:\
	obj_type* m_pobject;\
	ret_type (obj_type::* m_pmemfun)(args);\
};\
template<class ret_type,classparam>\
class bind##index : public bind_base##index<ret_type,ptype>\
{\
public:\
bind##index(ret_type (*pfun)(args))\
{\
	m_pfun = pfun;\
}\
virtual ret_type callfun(args)\
{\
	return m_pfun(var);\
}\
void set_bindfun(ret_type (*pfun)(args))\
{\
   m_pfun = pfun;\
}\
private:\
  void* m_pobject;\
	ret_type (*m_pfun)(args);\
};\
template<class ret_type,class obj_type, classparam> \
bindobj##index<ret_type,obj_type,ptype>* bindfun(obj_type* pclass, ret_type (obj_type::*pmemfun)(args))\
{\
	void *pRet = NULL;\
	bindobj##index<ret_type,obj_type,ptype>* pbind = new bindobj##index<ret_type,obj_type,ptype>(pclass, pmemfun);\
	return pbind;\
}\
template<class ret_type,classparam>\
bind##index<ret_type,ptype>* bindfun(ret_type (*pmemfun)(args))\
{\
	bind##index<ret_type,ptype>* pbind = new bind##index<ret_type,ptype>(pmemfun);\
	return pbind;\
}\
template<class ret_type, class obj_type, classparam>\
void rebindfun(bind_base##index<ret_type,ptype>* pbindobj,obj_type* pclass, ret_type (obj_type::*pmemfun)(args))\
{\
  bindobj##index<ret_type,obj_type,ptype>* pbind = static_cast< bindobj##index<ret_type,obj_type,ptype>* > (pbindobj);\
  pbind->set_bindfun(pclass,pmemfun);\
}\
template<class ret_type,classparam>\
void rebindfun(bind_base##index<ret_type,ptype>* pbindobj,ret_type (*pfun)(args))\
{\
   bind##index<ret_type,ptype>* pbind = static_cast<bind##index<ret_type,ptype> *> (pbindobj);\
   pbind->set_bindfun(pfun);\
}\
  template<class ret_type,classparam>\
  class zwbind##index\
  {\
  public:\
    zwbind##index()\
    {\
      m_pbindbase = NULL;\
    }\
    ~zwbind##index()\
    {\
     reset();\
    }\
    void reset()\
    {\
     SAFE_DELETE(m_pbindbase);\
    }\
    ret_type callfun(args)\
    {\
      if (m_pbindbase == NULL)\
      {\
        return (ret_type)-1;\
      }\
		  return m_pbindbase->callfun(var);\
    }\
    ret_type quick_callfun(args)\
    {\
      return m_pbindbase->callfun(var);\
    }\
    ret_type operator()(args)\
    {\
      return callfun(var);\
    }\
	bool isbinded()\
	{\
		return m_pbindbase != NULL;\
	}\
    template<class obj_type>\
    void bindfun(obj_type* pclass, ret_type (obj_type::*pmemfun)(args))\
    {\
      m_pbindbase = new bindobj##index<ret_type,obj_type,ptype>(pclass, pmemfun);\
    }\
    void bindfun(ret_type (*pmemfun)(args))\
    {\
      m_pbindbase = new bind##index<ret_type,ptype>(pmemfun);\
    }\
    template<class obj_type>\
    void rebindfun(obj_type* pclass, ret_type (obj_type::*pmemfun)(args))\
    {\
       reset();\
       bindfun(pclass,pmemfun);\
    }\
    void rebindfun(ret_type (*pfun)(args))\
    {\
        reset();\
        bindfun(pfun);\
    }\
  private:\
    bind_base##index<ret_type,ptype> *m_pbindbase;\
  };
DECLARE_BINDFUN(1,DECLARE_PARAMS(arg1_type), DECLARE_TPYE(class arg1_type),DECLARE_ARGS(arg1_type a1),DECLARE_VAR(a1));
DECLARE_BINDFUN(2,DECLARE_PARAMS(arg1_type,arg2_type), DECLARE_TPYE(class arg1_type,class arg2_type),DECLARE_ARGS(arg1_type a1, arg2_type a2),DECLARE_VAR( a1,  a2));
DECLARE_BINDFUN(3,DECLARE_PARAMS(arg1_type,arg2_type,arg3_type), DECLARE_TPYE(class arg1_type,class arg2_type,class arg3_type),DECLARE_ARGS(arg1_type a1, arg2_type a2, arg3_type a3),DECLARE_VAR( a1,a2,a3));
DECLARE_BINDFUN(4,DECLARE_PARAMS(arg1_type,arg2_type,arg3_type,arg4_type), DECLARE_TPYE(class arg1_type,class arg2_type,class arg3_type,class arg4_type),DECLARE_ARGS(arg1_type a1, arg2_type a2, arg3_type a3, arg4_type a4),DECLARE_VAR( a1,a2,a3,a4));
DECLARE_BINDFUN(5,DECLARE_PARAMS(arg1_type,arg2_type,arg3_type,arg4_type,arg5_type), DECLARE_TPYE(class arg1_type,class arg2_type,class arg3_type,class arg4_type,class arg5_type),DECLARE_ARGS(arg1_type a1, arg2_type a2, arg3_type a3, arg4_type a4, arg5_type a5),DECLARE_VAR( a1,a2,a3,a4,a5));
DECLARE_BINDFUN(6,DECLARE_PARAMS(arg1_type,arg2_type,arg3_type,arg4_type,arg5_type,arg6_type), DECLARE_TPYE(class arg1_type,class arg2_type,class arg3_type,class arg4_type,class arg5_type,class arg6_type),DECLARE_ARGS(arg1_type a1, arg2_type a2, arg3_type a3, arg4_type a4, arg5_type a5, arg6_type a6),DECLARE_VAR( a1,a2,a3,a4,a5,a6));
DECLARE_BINDFUN(7,DECLARE_PARAMS(arg1_type,arg2_type,arg3_type,arg4_type,arg5_type,arg6_type,arg7_type), DECLARE_TPYE(class arg1_type,class arg2_type,class arg3_type,class arg4_type,class arg5_type,class arg6_type,class arg7_type),DECLARE_ARGS(arg1_type a1, arg2_type a2, arg3_type a3, arg4_type a4, arg5_type a5, arg6_type a6, arg7_type a7),DECLARE_VAR( a1,a2,a3,a4,a5,a6,a7));
DECLARE_BINDFUN(8,DECLARE_PARAMS(arg1_type,arg2_type,arg3_type,arg4_type,arg5_type,arg6_type,arg7_type,arg8_type), DECLARE_TPYE(class arg1_type,class arg2_type,class arg3_type,class arg4_type,class arg5_type,class arg6_type,class arg7_type,class arg8_type),DECLARE_ARGS(arg1_type a1, arg2_type a2, arg3_type a3, arg4_type a4, arg5_type a5, arg6_type a6, arg7_type a7, arg8_type a8),DECLARE_VAR( a1,a2,a3,a4,a5,a6,a7,a8));
DECLARE_BINDFUN(9,DECLARE_PARAMS(arg1_type,arg2_type,arg3_type,arg4_type,arg5_type,arg6_type,arg7_type,arg8_type,arg9_type), DECLARE_TPYE(class arg1_type,class arg2_type,class arg3_type,class arg4_type,class arg5_type,class arg6_type,class arg7_type,class arg8_type,class arg9_type),DECLARE_ARGS(arg1_type a1, arg2_type a2, arg3_type a3, arg4_type a4, arg5_type a5, arg6_type a6, arg7_type a7, arg8_type a8, arg9_type a9),DECLARE_VAR( a1,a2,a3,a4,a5,a6,a7,a8,a9));

};
using namespace ZwBind;
#endif
#pragma once
#ifdef  PRETTYTEXTUTILS_EXPORTS
#define PRETTYTEXT_API		extern "C"  __declspec(dllexport)
#define PRETTYTEXT_CLASS	__declspec(dllexport)
#else
#define PRETTYTEXT_API    extern "C"  __declspec(dllimport)
#define PRETTYTEXT_CLASS   __declspec(dllimport)
#endif

#define ZWPRINTF
#ifndef SAFE_DELETE
#define SAFE_DELETE(p) do{ if(p){delete(p);  (p)=NULL;} }while(0)
#endif

#ifndef SAFE_DELETEARRAY
#define SAFE_DELETEARRAY(p) do{ if(p){delete[] (p);  (p)=NULL;} }while(0)
#endif

#ifndef SAFE_RELEASE
#define SAFE_RELEASE(p) do{ if(p){ (p)->Release();  (p)=NULL;} }while(0)
#endif

#ifndef SAFE_DELETEOBJ
#define SAFE_DELETEOBJ(p) do{ if(p){::DeleteObject(p);  (p)=NULL;} }while(0)
#endif

#define FAILBREAK(exp) if (!(exp)) break;

#define ZWSWAP(a,b) do \
{\
  a= (a)^(b);\
  b= (a)^(b);\
  a= (a)^(b);\
} while (0);
#define  NULL_STRA ""
#define  NULL_STRW L""
#define  APPDATA_FOLDER L"prettytext"

#define SAFE_FREE(p) do{ if(p){free(p);  (p)=NULL;} }while(0)
#define QK_MALLOC(p,t,len) p = (t*)malloc(sizeof(t)*len);

#define MEM_BYTE(x) ( *((unsigned char*)(x)))
#define MEM_WORD(x) ( *((unsigned short*)(x)))
#define MEM_DWORD(x) ( *((unsigned int*)(x)))

#define FIELD_SIZE( type, field ) sizeof( ((type *) 0)->field )

#define CONVERT_VAR_TYPE(type, var) ( (type *) (void *) &(var))
#define CONVERT_PTR_TYPE(type, ptr) ( (type *) (void *)(var))
#define ARRAY_SIZE(a) ( sizeof( (a) ) / sizeof( (a[0]) ) )

#define IF_FALSE_RETURN(exp,code) do{ if(!(exp)){return (code);} }while(0)

#define REVESE16(X)                 ((((uint16_t)(X) & 0xff00) >> 8) |(((uint16_t)(X) & 0x00ff) << 8))
#define REVESE32(X)                 ((((uint32_t)(X) & 0xff000000) >> 24) | \
										(((uint32_t)(X) & 0x00ff0000) >> 8) | \
										(((uint32_t)(X) & 0x0000ff00) << 8) | \
										(((uint32_t)(X) & 0x000000ff) << 24))
#define DISABLE_EVIL_CONSTRUCTORS(TypeName)    \
	TypeName(const TypeName&);                         \
	void operator=(const TypeName&)

#define ISSUCCESS(ret) ((ret >= 0))



#ifdef  __cplusplus
extern "C" {
#endif

  _CRTIMP void __cdecl _wassert(_In_z_ const wchar_t * _Message, _In_z_ const wchar_t *_File, _In_ unsigned _Line);

#ifdef  __cplusplus
}
#endif


#define ZWSHOWPOS                                 printf("%s:%d\n",__FILE__, __LINE__);

#define ZWMIN(x,y) ((x)<(y)?(x) : (y))
#define ZWMAX(x,y) ((x)>(y)?(x) : (y))

#define ZW_OFFSETOF(TYPE, MEMBER) ((size_t) &((TYPE *)0)->MEMBER)  

#define  DECLARE_GETINSTANCE(base) \
  public: \
  static base *CreateObject();\
  static const char	*s_pClassName;\
  static const char* ZwGetClassName();

#define  IMPLEMENT_GETINSTANCE(base,className,name) \
  base *className::CreateObject()\
{\
  return new className();\
}\
  const char* className::s_pClassName = name;\
  const char* className::ZwGetClassName()\
{return s_pClassName;}
#define SET_ADDR_INT(ad,val) *((int*)(ad)) = val;
#define GET_ADDR_INT(ad) (*((int*)(ad)))
#define ZWSIZE_KB (1024)  
#define ZWSIZE_MB (1024*1024)  
#define ZWZERO_VAR(v) memset(&v,0,sizeof(v));
#define LOW_BYTE(v) (v&0xff)

#ifdef __cplusplus
enum class ZwReturn {
  ZwReturn_Fail = -100000,
  ZwReturn_NullPtr,
  ZwReturn_FileNameConfict,
  ZwReturn_MallocFail,
  ZwReturn_ExitRecur = -1,
  ZwReturn_Zero = 0,
  ZwReturn_Success = 1
};
#define  nothrow_new new (std::nothrow) 
#define ZWNO_COPYABLE(cls)                                                                                  \
public:                                                                                                      \
  cls(const cls &) = delete;                                                                                 \
  cls &operator=(const cls &) = delete;

#define IMPL_SINGLE_INSTANCE(cls)                                                                            \
    static cls &Singleton()                                                                                \
    {                                                                                                        \
        static cls s_instance;                                                                               \
        return s_instance;                                                                                   \
    }
#endif

#define STACK_OR_HEAP_ALLOC(type, name, len, stack_cap)                                                      \
  type stackBuffer_##name[stack_cap];                                                                        \
  std::unique_ptr<type[]> heapBuffer_##name;                                                                 \
  type *name = stackBuffer_##name;                                                                           \
  if ((len) > (stack_cap)) {                                                                                 \
    heapBuffer_##name = std::make_unique<type[]>((len));                                                     \
    name              = heapBuffer_##name.get();                                                             \
  }

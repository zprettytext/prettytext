#pragma once
#include "editor\EditorModel\textbuffer\TextMemPool.h"

enum TEXTLINE_STATE {
  TEXTLINE_STATE_HIDE = 1 << 0,
  TEXTLINE_STATE_HAS_TAB = 1 << 1,
  TEXTLINE_STATE_ComboPreLine = 1 << 2,
  TEXTLINE_STATE_CAN_COLLAPSE = 1 << 4,
  TEXTLINE_STATE_IN_FUNCTION = 1 << 5,
  TEXTLINE_STATE_COLLAPSE = 1 << 6,
  TEXTLINE_STATE_NORMAL_ITEM = 1 << 7,
};

enum TEXTLINETRAIT_FLAGS {
    TEXTLINETRAIT_FLAGS_BIN_MODE  = 1 << 6,
    TEXTLINETRAIT_FLAGS_SOFTTAB   = 1 << 7,
    TEXTLINETRAIT_FLAGS_SHOWSPACE = 1 << 8,
  };

enum TEXT_LINE_EX_ITEM {
  TEXT_LINE_EX_WRAPPERINFO = 1,
  TEXT_LINE_EX_COLLAPSE,
  TEXT_LINE_EX_HTTPLINK,
  TEXT_LINE_EX_CACHEDOCPOS,
  TEXT_LINE_EX_CACHECHARPOS,
  TEXT_LINE_EX_GCATTRI,
};
#define CACHE_POSTION_LINE_LENGTH (128*1024)  //128K
namespace editor_model
{

  typedef struct _tagTextLineTrait {
    int _len_head_pad = 0;
    ZwStatus _flags = TEXTLINETRAIT_FLAGS_SOFTTAB;
    unsigned char* _originFileBuf = 0;
    int _tab_len = 4;
    TextMemPool* _pMemPool = nullptr;
  } TextLineTrait;

  


  enum ZWLINE_MEM_MODE {
    LINE_MEM_MODE_FILEBUF = 0,
    LINE_MEM_MODE_POOL = 1,
    // Text is an immutable, reference-counted SharedLineText. For a non-buf line
    // `_line_data` holds the SharedLineText*; for a buf line `BufferLine::_shared`
    // holds it and `BufferLine::_data` points at its raw base.
    LINE_MEM_MODE_SHARED = 2,
  };

#pragma pack(push, 4)

  struct p_line_wrap_item {
    int start_str_pos;
    int start_char_pos;
    int str_len;
  };

  struct p_line_wrap_info {
    int line_count;
    p_line_wrap_item wrap_item[1];
  };

  struct p_cache_docpos_info {
    int start_str_pos = 0;
    int start_char_pos = 0;
    double doc_pos = 0;
  };

  struct p_cache_charpos_info {
    int start_str_pos = 0;
    int start_char_pos = 0;
  };

  struct p_line_collapse_item {
    unsigned flags : 2;
    unsigned hideLines : 30;
    int tailCh;   // visual tail Unicode char count (0 = none)
    int tailPos;  // visual tail UTF-8 byte count; the bytes follow this struct
    unsigned char preText[4];
  };

  // Visual tail text of a collapsed line (e.g. `...` + the closing tag), stored
  // immediately after the collapse item; allocated by CheckGetCollapseItem().
  inline unsigned char *CollapseTailText(p_line_collapse_item *p) {
    return reinterpret_cast<unsigned char *>(p) + sizeof(p_line_collapse_item);
  }

  struct p_line_gc_info
  {
      int count;
      unsigned gc[1];
  };

  struct p_ex_line_item {
    int item_type;
    struct p_ex_line_item* p_next_item;
    char data[4];
  };

  struct p_line_header {
    union {
      struct {
        unsigned _len : 22;
        unsigned _mem_mode : 2;
        unsigned _status : 8; // must be last
      };
      unsigned _line_head;
    };
    p_line_header() { _line_head = 0; }
  };

  class BufferLine;
  struct EDITOR_MODEL_EXPORT NormalLine {
  public:
    struct {
      union {
        struct {
          unsigned _len : 22;
          unsigned _mem_mode : 2;
          unsigned _status : 8; // must be last
        };
        p_line_header _line_head; // for fast copy
      };

      union {
        unsigned _offset : 32;          // normal file
        unsigned char* _line_data = nullptr;      // normal pool
        BufferLine* _p_buffer_line; // buffer pool or file
      };
    };
    NormalLine() {};
    inline bool IsBufLine() { return !(_status & TEXTLINE_STATE_NORMAL_ITEM); }
    inline bool IsVisiable() { return !(_status & TEXTLINE_STATE_HIDE); }
    inline bool CanCollapse() { return !!(_status & TEXTLINE_STATE_CAN_COLLAPSE);}
    inline bool IsCollapsed() { return !!(_status & TEXTLINE_STATE_COLLAPSE); }
    inline bool IsComboPreLine() { return !!(_status & TEXTLINE_STATE_ComboPreLine); }
    inline void AdjustBuflintHeaderOnMoveCopy();
    int GetByteLen();
    int GetLogicLines();
    int GetSubLines();
    void SetSubLines(int lines);
    void SetLength(int len);
    void InitLine();
  };
#pragma pack(pop) 
}
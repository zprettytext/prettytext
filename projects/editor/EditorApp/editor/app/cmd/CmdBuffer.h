#pragma  once
#include <unordered_map>

namespace editor_app {

#define BUFFER_LINE_WIDTH   100
#define BUFFER_LINE_HIGHT   320
#define BUFFER_LINE_WIHI ((BUFFER_LINE_HIGHT<<16) + 100)
#define CMD_BUFFER_INFO(p) ((p_cmd_line_pre_item*)(p))
#define CMD_BUFFER_STR_LEN(p) (((p_cmd_line_pre_item*)(p))->line_str_len)
#define CMD_BUFFER_TRAIT(p) (((p_cmd_line_pre_item*)(p))->trait)
#define ColorAttri_GitBranch   1

  typedef struct _tagCmdColorAttri {
    unsigned offset : 28;
    unsigned flags : 4 = 0;
    int len;
    uint32_t fgColor;
    uint32_t bgColor;
  } CmdColorAttri;

  typedef struct _tagCmdGcAttri
  {
    unsigned index : 30;
    unsigned width : 2;
  } CmdGcAttri;

  typedef struct _tagCmdLineExtAttri
  {
    CmdColorAttri* colorAttri   = nullptr;
    int            colorCount   = 0;
  } CmdLineExtAttri;

  typedef struct _tagBufferLineItem
  {
    unsigned line_str_len : 28;
    unsigned trait : 4;
  } p_cmd_line_pre_item;

  typedef struct _tagModifyLineTrait {
    int lineNumber;
    int trait;
  } ModifyLineTrait;

  class CmdApp;
  class CmdBuffer
  {
  public:
    virtual ~CmdBuffer()
    {

    }

    // Extended line attribute access (colorAttri / gcAttri stored in map, per-line optional)
    CmdLineExtAttri* GetLineExtAttri(int lineNum);
    CmdLineExtAttri& GetOrCreateLineExtAttri(int lineNum);
    void FreeLineExtAttri(int lineNum, editor_model::TextLineTrait* pTrait);
    bool HasLineExtAttri(int lineNum) const;

    // Model rows [startLine..endLine] were removed; free their extended
    // attributes and shift the remaining entries' keys down by the removed count.
    void RemoveLineExtAttriRange(int startLine, int endLine);

    // Rebuilds the console text in a fresh memory pool: lines [keepFromLine..end]
    // are copied out (text, prefix bytes, colors, double-width markers), the old
    // pool is released, and the lines are re-created in the new one. Used after a
    // clear scroll so the memory of the removed scrollback is returned instead of
    // sitting in the pool's free lists.
    // Returns the number of lines kept, or -1 when nothing was rebuilt.
    int  CompactFromLine(int keepFromLine);

    void SyncGitLocal();
    void AddBufferLine(const ConsoleBufferLine* bufferLine, const ConsoleBufferLineAttri* lineAttri, int attriCount,
                       const uint8_t* gcAttri, uint32_t gcCount);
    void AddBufferLineAttri(const ConsoleBufferLineAttri* lineAttri, int attriCount, editor_model::TextLine& line_info);
    void AddGitBranchToLine(editor_model::TextLine& textLine,std::vector<CmdColorAttri>& colorAttris);
    bool GetPathBranchInfo(const ZwStringW& pathA);
    void AddGitBranchColorInfo(int strOffset, int tokenLen,std::vector<CmdColorAttri>& colorAttris);
    void EndProcessBuffer(const std::vector<ModifyLineTrait>& modfiyLines,int trimStartLine);
    void ReplaceBranchName(const GitBranchInfo* gitInfo);
    bool GetLineByNumber(int line_number, editor_model::TextLine& line_info);
    void OnIdle(int64_t idleCnt);
    void ResetGitLocalSync();
    void ClearGitBranchInfo(const ZwStringW& repoPath, const ZwStringW& headPath);
    void AdjustGitBranchCaretPos();
    std::unique_ptr<GitBranchInfo>_branchInfo;
    CmdApp              *_app = nullptr;
    POINT               _ptCaret;
    int                 _evictedLines = 0;
    int                 _clearLines = 0;
  private:
    std::unordered_map<int, CmdLineExtAttri> _lineExtAttriMap;
  };
}
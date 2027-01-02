#pragma  once
namespace editor_app {
  typedef struct _tagSearchResultSegout {
    int                 ch_offset;
    int                 str_offset;
    int                 str_len;
    int                 start_index;
    int                 displayPrefixLen;
    int                 count;
    unsigned char       buffer[1024];
    editor_model::AppSearchResult* res = nullptr;
  }SearchResultSegout;

  class SearchLineSegHelp
  {
  public:
    void SegmentSearchResult(editor_model::TextLine* pLine,editor_model::AppSearchResult* res);
    int  GetSegmentLine(editor_model::AppSearchResult* res, int startIndex);
  public:
    editor_model::LineIterator _line_iter;
    int               _cur_str_pos = 0;
    int               _cur_char_pos = 0;
    std::vector<SearchResultSegout> _segmentResults; 
  };
}
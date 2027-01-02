#pragma once

namespace editor_model
{
  class TextModel;
  class BackForwardViewSearch
  {
  public:
    std::string            _searchStr;
  public:
    ZwKmpSearch<unsigned char>  _forwardSearch;
    ZwKmpSearch<unsigned char>  _backwardSearch;

  public:
    bool  SearchNext(TextModel* model, const  SearchInputPara& inPara,SearchOutPara &outPara);
    bool  SearchPrev(TextModel* model, const  SearchInputPara& inPara,SearchOutPara &outPara);

    int ReplaceAll(TextModel* model,const  SearchInputPara& inPara, const std::string& text);
    bool ReplaceText(TextModel* model, const  SearchInputPara& inPara,const Range &textRange, const std::string& text);
  private:
    void  SetSearchText(const  SearchInputPara& inPara);
    bool  SearchNext(TextModel* model, POINT& ptStart,SearchOutPara &outPara);
    bool  SearchPrev(TextModel* model, const POINT& ptStart,SearchOutPara &outPara);
   
  };
}
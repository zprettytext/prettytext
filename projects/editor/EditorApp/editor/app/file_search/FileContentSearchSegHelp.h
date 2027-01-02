#pragma  once

namespace editor_app
{
    enum ZWSELECT_CHAR_TYPE
    {
        ZWSELECT_CHAR_TYPE_LETTER = 1 << 0
        , ZWSELECT_CHAR_TYPE_SYMBOL
        , ZWSELECT_CHAR_TYPE_CHARACTER
        , ZWSELECT_CHAR_TYPE_SPACE
    };

    class ZwEditorView;
    class FileContentSearchSegHelp
    {
    public:
        FileContentSearchSegHelp(char* pFileData, int len, int searchStrLen);

        BOOL AddPosition(int pos);
        void OutputResult();
        BOOL HasPosition();
        unsigned char* GetData();
        int GetLength();
        ~FileContentSearchSegHelp()
        {

        }

    public:
        int                 _start_pos;
        int                 _end_pos;
        int                 _occur_count;
        int                 _maxLineLen;
        int                 _searchStrLen;
    private:
        int                 _prev_pos = -1;
        int                 _cache_pos;
        char* _file_data;
        int                 _output_win_wide;
        int                 _len;

        BOOL _addPosition(int pos);
    };
}
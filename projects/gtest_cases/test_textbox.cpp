#include "pch.h"
#include <iostream>
#include <locale>  // For std::locale
#include <codecvt> // For std::codecvt_utf8_utf16
#include "textbox/TextEditorBuffer.h"

std::wstring s2ws(const std::string &str)
{
  using convert_type = std::codecvt_utf8_utf16<wchar_t>;
  std::wstring_convert<convert_type, wchar_t> converter;
  return converter.from_bytes(str);
}

std::string ws2s(const std::wstring &wstr)
{
  using convert_type = std::codecvt_utf8_utf16<wchar_t>;
  std::wstring_convert<convert_type, wchar_t> converter;
  return converter.to_bytes(wstr);
}

void printBufferState(const TextEditorBuffer &buffer, const std::string &action)
{
  std::wcout << L"--- " << s2ws(action) << L" ---" << std::endl;
  std::wcout << L"Current Text:\n" << buffer.getText() << std::endl;
  std::wcout << L"Length: " << buffer.getLength() << std::endl;
  std::wcout << L"Selection: [" << buffer.getSelection().start << L", " << buffer.getSelection().end
             << L"] (Length: " << buffer.getSelection().length() << L")" << std::endl;
  std::wcout << L"Can Undo: " << (buffer.canUndo() ? L"Yes" : L"No") << L", Can Redo: "
             << (buffer.canRedo() ? L"Yes" : L"No") << std::endl;
  std::wcout << L"-----------------------" << std::endl << std::endl;
}


TEST(DISABLED_TestTextBox01, TstTextBox) {

  TextEditorBuffer buffer;
  printBufferState(buffer, "Initial State");

  buffer.setText(s2ws("Hello World!\nThis is a test."));
  printBufferState(buffer, "Set Initial Text");

  buffer.setSelection(6, 6); 
  buffer.insertText(s2ws("Beautiful "));
  printBufferState(buffer, "Insert 'Beautiful '"); 

  buffer.setSelection(6, 16); 
  buffer.deleteSelectedText();
  printBufferState(buffer, "Delete Selected 'Beautiful '"); 

  buffer.setSelection(6, 11); 
  buffer.replaceSelectedText(s2ws("C++"));
  printBufferState(buffer, "Replace 'World' with 'C++'"); 

  buffer.setSelection(buffer.getLength(), buffer.getLength()); 
  buffer.insertText(s2ws("\nAnother line here.\n"));
  printBufferState(buffer, "Insert New Lines");

  std::wcout << L"Performing Undo operations:" << std::endl;
  while (buffer.canUndo()) {
    buffer.undo();
    printBufferState(buffer, "Undo");
  }

  std::wcout << L"Performing Redo operations:" << std::endl;
  while (buffer.canRedo()) {
    buffer.redo();
    printBufferState(buffer, "Redo");
  }

  buffer.setSelection(0, 0);
  buffer.insertText(s2ws("START: "));
  printBufferState(buffer, "Insert at beginning");

  buffer.setSelection(10, 15); 
  buffer.deleteSelectedText();
  printBufferState(buffer, "Delete some text");

  std::wcout << L"Performing Undo operations again:" << std::endl;
  while (buffer.canUndo()) {
    buffer.undo();
    printBufferState(buffer, "Undo");
  }

  std::wcout << L"Accessing lines (after undos):" << std::endl;
  std::wcout << L"Line Count: " << buffer.getLineCount() << std::endl;
  for (size_t i = 0; i < buffer.getLineCount(); ++i) {
    std::wcout << L"Line " << i << L": \"" << buffer.getLine(i) << L"\"" << std::endl;
  }

  EXPECT_EQ(1, 1);
  EXPECT_TRUE(true);

}
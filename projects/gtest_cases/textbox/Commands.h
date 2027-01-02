#pragma once

#include <string>
#include <cstddef> // For size_t
#include <memory>  // For std::shared_ptr (optional, for advanced command management)

// 前向声明 TextEditorBuffer
class TextEditorBuffer;

/**
 * @brief 命令接口，所有可撤销/重做操作的基类。
 */
class ICommand {
public:
  virtual ~ICommand() = default;
  virtual void execute(TextEditorBuffer& buffer) = 0; // 执行命令
  virtual void undo(TextEditorBuffer& buffer) = 0;    // 撤销命令

  // 可以在这里添加其他方法，例如：
  // virtual bool canMergeWith(const ICommand& other) const { return false; } // 用于合并连续操作，优化撤销历史
};

/**
 * @brief 插入文本的命令。
 */
class InsertCommand : public ICommand {
public:
  InsertCommand(size_t pos, const std::wstring& textToInsert);
  void execute(TextEditorBuffer& buffer) override;
  void undo(TextEditorBuffer& buffer) override;

private:
  size_t m_position;        // 插入位置
  std::wstring m_insertedText; // 插入的文本内容
};

/**
 * @brief 删除文本的命令。
 */
class DeleteCommand : public ICommand {
public:
  DeleteCommand(size_t pos, size_t length, const std::wstring& deletedContent);
  void execute(TextEditorBuffer& buffer) override;
  void undo(TextEditorBuffer& buffer) override;

private:
  size_t m_position;        // 删除起始位置
  size_t m_length;          // 删除长度
  std::wstring m_deletedText; // 被删除的文本内容，用于撤销
};

/**
 * @brief 替换文本的命令。
 */
class ReplaceCommand : public ICommand {
public:
  ReplaceCommand(size_t pos, size_t length, const std::wstring& oldContent, const std::wstring& newContent);
  void execute(TextEditorBuffer& buffer) override;
  void undo(TextEditorBuffer& buffer) override;

private:
  size_t m_position;        // 替换起始位置
  size_t m_length;          // 被替换文本的长度
  std::wstring m_oldText;   // 被替换的旧文本内容，用于撤销
  std::wstring m_newText;   // 替换进去的新文本内容
};
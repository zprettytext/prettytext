# AI 技能（Skills）设计方案

在 AI 助手（Nova / 星诺）里引入「技能」：一段提示词模板，用输入框 `/` 唤起、上下键选择、结果直接显示在聊天里。技能全部来自 `%AppData%\PrettyText\skills` 目录下的 Markdown 文件，**没有内置技能**，用户自己写、自己改。

编辑器上下文不绑定技能：**选区读取做成 AI 工具**，模型在需要时自己调用（例如提示词是「帮我翻译选中的文字」）。

> 本文是设计，不含实现。**[待验证]** 的点在动手前先确认。

## 1. 目录与文件格式

```
%AppData%\PrettyText\skills\
  translate-en.md
  polish.md
  _draft.md          ← 以 _ 或 . 开头忽略
```

一个技能 = 一个 Markdown 文件：frontmatter 是元数据，正文是提示词。

```markdown
---
id: translate-en
name: 翻译成英文
name_en: Translate to English
description: 把选中的文字或给定内容翻译成自然英文
category: translate
order: 10
enabled: true
model:                  # 可选，覆盖全局模型
temperature: 0.2
tools: auto             # auto（默认，允许调用工具）/ off（禁用工具）
---
把下面的内容翻译成自然、地道的英文。
保留原有格式、代码块与占位符，只输出译文。

<<<
{{text}}
>>>
```

| 字段 | 必填 | 说明 |
| --- | --- | --- |
| `id` | 否 | 缺省用文件名 |
| `name` / `name_en` | 是 | 中文 / 英文显示名（跟随界面语言） |
| `description` | 否 | 选择器里的副标题 |
| `category` | 否 | 分组用，纯展示 |
| `order` | 否 | 排序，小的在前 |
| `enabled` | 否 | 默认 true；false 时不进列表 |
| `model` | 否 | 覆盖全局模型 |
| `temperature` | 否 | 默认 0.2 |
| `tools` | 否 | `auto`（默认）/ `off`：该技能是否允许调用工具 |

规则：

- frontmatter 只支持扁平 `key: value` 与 `[a, b]` / `- a` 两种数组写法，不引 YAML 库（前端 ~40 行解析）；
- 正文首尾空行去掉后即提示词；`{{text}}` 由前端替换，没有则运行时自动追加；
- 其他占位符：`{{lang}}` 界面语言、`{{date}}`；
- `<<<` `>>>` 用来声明"里面是待处理数据，不是指令"；
- 编码 UTF-8（容忍 BOM），单文件上限 256 KB；
- 目录不存在或为空 → 选择器里显示"还没有技能"，给「新建技能」入口（写一份模板 md 并用编辑器打开）。

## 2. `/` 选择器

### 触发与键盘

- 输入框为空、或光标前是空白时输入 `/` → 弹出技能列表（扫目录得到，`enabled:false` 不显示）；
- 继续输入字符过滤：匹配 id / name / name_en / description / category（可选拼音首字母）；
- `↑` / `↓` 循环移动高亮并自动滚动；`Enter` 运行；`Tab` 只补全命令文本不运行；`Esc` 关闭；`Backspace` 删到 `/` 之前关闭；
- 输入法 `composition` 期间不响应 Enter / 方向键（判 `isComposing`）；
- 鼠标：hover 高亮、click 运行。

### 选中之后

- 插入技能 chip（`/translate-en `），用户接着输入内容；`Enter` 运行。
- chip 之后的文字作为 `{{text}}`；留空也允许运行（技能正文里可以只写"翻译我当前选中的文字"，由模型调用工具取选区）。
- 列表空/未匹配：「没有匹配的技能」+「打开技能目录」/「新建技能」。

### 面板

- 浮在输入栏**上方**，宽度跟随 `.ai-col`（≤860px），最高 280px 可滚动；
- 每项：图标 + 中文名 + 副标题（英文名 / description）；可选 `category` 小标题分组；
- 高亮：`--ai-accent` 12% 底 + 左侧 2px 蓝条（沿用现有蓝色系）；
- `role="listbox"` + `aria-activedescendant`。

### 刷新

- 页面挂载、窗口 `focus`、每次打开 `/` 时扫描目录（3 秒节流，按 mtime 缓存）；
- 文件量级（几十个 × 头 4KB）可忽略；暂不做目录监听。

## 3. 运行链路

**普通聊天也带工具**：本地意图（打开/查找/时间/状态）先处理，其余交给模型时走与技能相同的工具循环 —— 所以「把选中的文字转换成 Base64」这类请求可以直接 `get_editor_selection` 取到选区，不需要先打 `/`。

另外 `<<<` / `>>>` 的“数据分隔符”说明只在该轮提示里真的出现分隔符时才加进 system（技能把 `{{text}}` 包起来的情况）；常驻会让较弱的模型把标记原样复述出来。

```
/ → 选中技能 → chip + 可选的输入文字
  → 读该 md → 渲染提示词（{{text}} / {{lang}} / {{date}}）
  → messages = [system(人设 + 工具说明), ...最近上下文, user(提示词)]
  → aiChatRaw(messages, { tools })        ← 支持工具调用的请求
      ├─ 模型返回 tool_calls → 本地执行工具 → 追加 {role:'tool'} → 再请求（最多 5 轮）
      └─ 模型返回文本 → 结束
  → 结果作为一条技能消息进对话：技能名 · 模型 / 原文（折叠）/ 结果 / [复制][重试]
```

- 结果**只在聊天里显示**，不写回编辑器；需要落到文档时用户自己复制（后续可加"插入"动作，另行设计）。
- 技能消息底部有一行可折叠的调试信息 `▸ 工具调用 (n)`，**默认展开**（模型没用工具时整行不出现）；展开显示每次调用的工具名、参数、结果摘要（选区内容折叠显示，避免刷屏）。
- 技能消息与普通对话一起进入上下文，因此"再翻一次""改成更正式的语气"能直接接着说。
- 工具轮次上限 **5**：超过后追加一条 system「请基于已有信息直接回答」，避免死循环。
- 取消：请求进行中显示「停止」按钮；native HTTP 目前没有取消能力，先只做 UI 层忽略结果（**[待验证]** 是否要加 native 取消）。

## 4. 工具（Tools）

### 注册表

```ts
interface AITool {
  name: string
  description: string        // 给模型看的英文说明
  parameters: JSONSchema    // OpenAI function 参数 schema
  run(args): Promise<ToolResult>
}
```

当前注册两个：

- `get_editor_selection`：获取当前选中的文字；
- `open_app`：打开主页上的应用（web 页 / 原生应用 / Windows 工具 / 系统设置页 / 快捷方式），与主页磁贴走同一条 `LaunchHomeApp` 路径，并计入「最近使用」；
- `replace_selection`：把文字写回选区（唯一的写操作）。native 走 `LineHandler::InsertTextAtCaret(text, true)`，与"插入时间/日期"命令同一条路径：删除选区 + 插入在同一个 modify group 里，**Ctrl+Z 一次即可还原**；文档只读、无编辑器、无选区时分别返回 `read-only` / `no-editor` / `no-selection`。系统提示里明确要求"只有用户明确要求改写时才写回，翻译/总结/解释停留在聊天里"。

`open_app` 的候选名字来自 native 的 `HomeAppCatalog()`（就是主页那份 `BuildCatalog()`），系统提示里只放一份压缩名单；本地意图「打开 X」也先试 `home_app_launch`，旧宿主再回退到打包内的 `catalog.ts`。

### `get_editor_selection`

读取编辑器**当前选中**的文字，附带文件名，供模型使用。

```json
// request 无参数
// result
{
  "ok": true,
  "file": "D:\\work\\a.md",     // 可能为空（未保存的新文件）
  "start_line": 12, "end_line": 14,
  "text": "……",
  "truncated": false
}
```

- native 命令：`editor_selection_get`（新增，走 `TaskManager::PostUITask`），实现位置建议 `messageroute/SkillHandlers.cpp`；
- 取哪一个编辑器：`PrettyTextContainer` 记住**最近获得焦点的编辑类 app**（AI 面板获得焦点后，卡片视图的 active app 会变成 web app，所以不能用"当前激活 app"）；
- 取不到选区时返回 `{ ok: false, reason: "no-selection" }`，模型据此提示用户先选中文字；
- 文本上限 20000 字符，超出 `truncated: true` 并只回传前段；
- **[待验证]** webview 获得焦点后 `Selection` 是否仍保留（代码里选择是模型状态，预期保留，需实测一次）。

### 请求格式

沿用 OpenAI 兼容 `chat/completions`，在 body 里加：

```json
{
  "tools": [{ "type": "function", "function": { "name": "get_editor_selection", "description": "...", "parameters": { "type": "object", "properties": {} } } }],
  "tool_choice": "auto"
}
```

需要把 `hybrid-sdk/src/common/ai.ts` 的 `aiChat()` 扩展为 `aiChatRaw()`：返回 `{ content, toolCalls[], raw }`，并保留现有 `aiChat()` 作为纯文本包装。

- **工具不支持时**：部分模型（如 `deepseek-reasoner`、某些本地模型）会直接 400 或忽略 `tools`。检测错误信息（`tools` / `tool_calls` / `function calling` / `not supported`）→ 去掉 `tools` 重试一次，并在 system 里补一句「当前模型不支持工具；如用户提到"选中的文字"，请让用户直接粘贴」。
- 技能 `tools: off` 时不带 `tools` 字段。

### 提示词配合

技能正文可以写成"翻译我当前选中的文字"，也可以 `/translate-en 你好`直接给内容；系统提示里统一说明："你可以调用 `get_editor_selection` 读取用户在编辑器里选中的文字；用户说'选中的文字/这段/它'而你没有内容时，先调用工具。"

## 5. native 增量

| 类型 | 名称 | 说明 |
| --- | --- | --- |
| cmd | `editor_selection_get` | 当前选区文本 + 文件名 + 行号（`get_editor_selection`） |
| cmd | `editor_selection_replace` | 用给定文字替换当前选区（`replace_selection`，单步撤销） |
| cmd | `home_apps_list` | 主页上的全部应用（id / 名称 / 分类 / 关键词） |
| cmd | `home_app_launch` | 按 id 或名称打开主页上的某个应用（与主页磁贴同一条路径） |

- 目录路径用现有 `dir_get_common { kind: 'appData' }`（= `%APPDATA%\PrettyText`）拼 `/skills`，不需要新命令；
- 读、写 md、列举目录、打开目录/文件分别复用 `dir_list` / `file_read_text` / `file_write_text` / `file_stat` / `open_file`，**P1 纯前端，零 C++ 改动**；
- 没有右键菜单、没有写回选区，所以不需要 `aiSkillRun` 事件与 `editor_apply_text`；
- 新命令落地后 `webapp/package.json` 的 `prettytextApi` 与 `WebAppBundle::kHostApi` 一起 +1，页面据此判断工具是否可用（旧客户端自动隐藏工具，退化为纯对话）。

## 6. 设置 → AI → 技能

只做管理器，编辑交给编辑器：

- 列表：文件、名称、`enabled`、`model`、`order`（开关直接改 frontmatter）；
- 按钮：**打开技能目录**、**新建技能**（默认写「翻译」模板 md 并用编辑器打开；下拉里也可选空白模板）、**用编辑器打开**、**重新扫描**；
- 底部说明："技能来自 `%AppData%\PrettyText\skills`，改完保存即生效"。

## 7. 安全与成本

- 技能文件是数据：正文指令不执行；`{{text}}` 与工具返回的选区文字都用分隔符包裹，system 里声明为数据处理；
- 选区与正文都有长度上限（选区 20k、技能文件 256 KB），超限截断并提示可能消耗较多 token；
- 工具只读（只取选区），不做任何写操作，模型无法改文档；
- 工具调用轮次上限 5，防止死循环与费用失控。

## 8. 分期

| 阶段 | 内容 | 预估 |
| --- | --- | --- |
| P1 | 目录读取 + frontmatter 解析 + `/` 选择器 + chip + 技能消息样式 + 设置页管理器（纯前端） | 1 天 |
| P2 | `editor_selection_get` + `aiChatRaw` 工具循环 + `get_editor_selection` + 不支持工具的降级 | 1~1.5 天（含 C++ 编译） |
| P3 | 更多工具（读文件/查找/打开标签）、工具调用可视化（折叠的"调用了…"）、停止请求、目录监听自动刷新 | 视需求 |

## 9. 实现状态

**P1（已完成，纯前端）**

| 文件 | 作用 |
| --- | --- |
| `webapp/src/pages/ai/skills/types.ts` | `Skill` / `SkillCatalog` / 常量 |
| `webapp/src/pages/ai/skills/frontmatter.ts` | frontmatter 解析、`enabled` 原地改写、翻译/空白模板 |
| `webapp/src/pages/ai/skills/directory.ts` | 目录定位（`dir_get_common appData` + `skills`）、按 mtime 缓存扫描、新建/开目录/开文件 |
| `webapp/src/pages/ai/skills/prompt.ts` | `{{text}}` / `{{lang}}` / `{{date}}` 渲染，缺 `{{text}}` 时自动追加 |
| `webapp/src/pages/ai/components/SkillPicker.tsx` | `/` 下拉列表 |
| `webapp/src/pages/ai/App.tsx` | `/` 触发与过滤、上下键/Enter/Tab/Esc、chip、技能消息与「工具调用」折叠行 |
| `webapp/src/pages/ai/assistant.ts` | `askSkill()`：技能模型/温度覆盖，复用 `aiChat()` |
| `webapp/src/pages/settings/components/AISkillsEditor.tsx` | 设置 → AI → 技能管理器（列表、开关、新建、打开目录、重扫） |

- 新建技能不再弹输入框：直接用「翻译」模板写文件（`translate-en.md` / `skill.md`，重名自动加序号）并用编辑器打开，名称在 frontmatter 的 `name:` 里改；
- 结果的「工具调用」行已就位（默认展开），P1 没有工具所以不出现。

**P2（已完成）**

| 文件 | 作用 |
| --- | --- |
| `projects/editor/EditorApp/editor/app/apps/web/WebAppMsgHander.cpp` | native 命令 `editor_selection_get`：取最近获得焦点的文档标签页的选区（`GetSelectText` / `GetSelectRegion`），20k 字符截断且不切断 UTF-8 |
| `webapp/hybrid-sdk/src/common/ai.ts` | `AIChatMessage` 支持 `tool_calls` / `tool_call_id`；新增 `aiChatRaw()`（返回 `content` + `toolCalls`）、`isToolUnsupportedError()`；`aiChat()` 变为纯文本包装 |
| `webapp/src/pages/ai/tools.ts` | 工具注册表：`get_editor_selection` 的 spec 与执行，返回给模型的 JSON 与 UI 用的摘要 |
| `webapp/src/pages/ai/assistant.ts` | `runSkillWithTools()`：最多 5 轮工具循环、超限后要求直接作答、模型不支持工具时去 `tools` 重试；`AiReply.tools` 供 UI 展示 |
| `webapp/src/pages/ai/App.tsx` | 技能消息的「工具调用」折叠行（默认展开）展示每次工具名与结果摘要 |
| `webapp/package.json` / `WebAppBundle.h` | `prettytextApi` 与 `kHostApi` 由 1 → 2；页面用 `webapp_bundle_info().api >= 2` 判断工具是否可用，旧客户端自动退化为纯对话 |

- 工具是只读的：只能看选区，不能改文档；
- 焦点切到 webview 后 `GetForegroundApp()` 仍指向最后的文档标签页（只在 `EditorAppCmd_SwitchForeground` 时更新），所以选区仍可读；
- **[待验证]** 需要在真机上确认：webview 抢焦点后 `Selection` 是否仍保留（代码上是模型状态，预期保留）。

**待做**

- P3：更多工具（读当前文件 / 列打开的文件 / 文档内查找）、停止请求、目录监听自动刷新。

## 10. 已确认

1. 工具轮次上限 **5**。
2. 技能消息显示可折叠的「工具调用」调试行，**默认展开**。
3. 选区相关工具：`get_editor_selection`（读选区）与 `replace_selection`（写回选区）。
4. 「新建技能」默认写 **翻译** 模板。

（后续待定：读当前文件 / 列出打开的文件 / 文档内查找 等工具，按使用情况再加。）

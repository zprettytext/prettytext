# AI 助手（Nova / 星诺）

WebView2 内的 AI 聊天页，由 Pi AI 桥接层对接任意 OpenAI 兼容的 chat completions 接口。

- 页面地址：`https://prettytext.localhost/ai`
- 入口：标题栏「右侧 AI 面板」按钮（`common_control_right_layout`），首次展开时加载该页
- 设置入口：**设置 → AI**

## 页面文件

| 文件 | 作用 |
| --- | --- |
| `webapp/src/pages/ai/App.tsx` | 聊天界面：消息气泡、流式打字、输入栏、头像 |
| `webapp/src/pages/ai/assistant.ts` | 一轮对话：先本地意图，再走模型 |
| `webapp/src/pages/ai/catalog.ts` | 可启动的应用/系统工具目录与名称匹配 |
| `webapp/src/pages/ai/lang.ts` | 中英文案（名称、首条问候、失败提示） |
| `webapp/src/pages/settings/components/AIConfigEditor.tsx` | 设置页 AI 表单：提供方 / 接入地址 / 模型 / Token |
| `webapp/hybrid-sdk/src/common/ai.ts` | Pi AI 桥接：配置读写 + `aiChat()` |
| `webapp/src/scripts/make-nova-icon.py` | 从参考图生成 `public/icons/nova*.png` |

## 配置存储

整个配置作为一个**加密属性**保存，key 为 `ai.config`（`property_get/property_set`，`encrypted: true`）：

```json
{ "provider": "openai", "baseUrl": "https://api.openai.com/v1", "model": "gpt-4o-mini", "token": "sk-..." }
```

- 设置页 `Settings → AI` 编辑该对象；`AIConfigEditor` 只在切换提供方时用预设填 `baseUrl` / `model`，其余字段始终可改。
- 预设见 `AI_PROVIDERS`（OpenAI / DeepSeek / Moonshot / 智谱 GLM / OpenRouter / Ollama / 自定义）。
- Token 只存在加密属性里，不写入 `setting_new.json`，也不随 webapp 包分发。

## 请求通道

`aiChat()` 走 native 的 `http_post`（`HttpRequestMessageHander` → `AriaDowloadMgr::Post`），而不是页面 `fetch`：页面源是 `https://prettytext.localhost`，多数提供方不返回 CORS 头，用 native 通道可以直连。

```
POST <baseUrl>/chat/completions
Authorization: Bearer <token>
{ "model": "<model>", "messages": [...], "stream": false, "temperature": 0.7 }
```

响应取 `choices[0].message.content`；非 2xx、`error.message` 或空内容都会以页面语言的提示抛给聊天区。当前为非流式：连接成功后仍由页面做逐字打字效果。

## 资源回收

右侧 AI 面板隐藏后不会立刻释放 WebView；连续隐藏 **5 分钟**才关掉，再次打开自动重建并重新加载 `/ai`。

- `PrettyTextContainer::SetRightPaneVisible()` 隐藏时用 `TaskManager::UpdateOrCreateDelayUITask` 起一个 5 分钟定时器，显示时取消；
- 定时器到期调 `ReleaseRightPaneWebView()` → `element_ui::webview::ReleaseWebView()` → `MsEdgeWebView2::ReleaseWebView()`：走 `CloseWebView()` 摘掉 WebView2 事件并释放 controller，再清空 `m_webview2` / 版本化接口 / composition visual；
- sink 与消息处理器保留，下次 `set_cmd(url, ...)`（`Navigate` 发现 `m_webview2 == nullptr`）会通过它们重建 controller，`webview_created` 因此重新变为 false，容器就会重新导航；
- WebView2 的 environment 是进程级静态变量（多个 webview 共享），不动它；释放的是这个页面的 controller 与渲染进程资源；
- 关窗时（`OnExitApp` / 析构）取消定时器，并用 `_alive` 令牌防止延迟任务回调到已销毁的容器。

### 会话保留（仅限本次启动）

释放会丢掉页面里的对话，所以 AI 页把聊天记录镜像进 `localStorage`（`ai.session.v1`），但**只在本次客户端启动内有效**：

- native 命令 `app_session_id`（`AppHandlers.cpp`）返回本进程的随机 id（`QueryPerformanceCounter` + PID），每次启动都不同；
- `webapp/src/pages/ai/session.ts` 存储 `{ sessionId, savedAt, messages, history }`，加载时若 `sessionId` 与当前进程不符就丢弃并清空 key；
- 只在消息不再流式输出时写入（避免存下半截回复），最多保留最近 80 条消息与最近上下文；
- 卡片类消息只存 app id（`cardId`），恢复时用 `catalog.entryById()` 重新解析；
- 客户端不支持 `app_session_id`（旧版本或 Vite dev）时直接跳过持久化，聊天仍在内存里正常工作。

`prettytextApi` / `kHostApi` 因此升到 **3**：旧客户端不会接受声明 api 3 的远端包。

## 一轮对话的处理顺序

1. **本地意图**（不需要 Token）：`打开 <应用>`、`查找 <应用>`、时间、系统状态、常用应用总结、帮助。
2. **模型**：其余问题带上系统提示（人设 + 内置应用清单 + 回答语言）和最近 12 条上下文发给提供方。
3. **未配置**：提示去 **设置 → AI** 填写，并给一张可直接打开设置页的卡片。

页面在窗口重新获得焦点时会丢弃缓存的配置（`invalidateAIConfig()`），所以在设置页改完 Token 回来即可生效，无需刷新页面。

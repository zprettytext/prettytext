# WebApp 多语言（i18n）

`webapp/` 下的每个页面是独立的 Vite 入口，各自带文案。没有共享的 i18n 库，也没有宿主下发的语言包 —— 每个页面自己决定跟不跟随系统语言。

## 1. 现状（2026-12-02）

| 页面 | 状态 | 说明 |
|---|---|---|
| `calendar` | ✅ 双语 | `lang.ts` |
| `fileunlock` | ✅ 双语 | `lang.ts` |
| `gifrecorder` | ✅ 双语 | `lang.ts` |
| `imageviewer` | ✅ 双语 | `lang.ts` |
| `docviewer` | ✅ 双语 | `lang.ts` |
| `taskmanager` | ✅ 双语 | `lang.ts` |
| `account` | ✅ 双语 | 文案内联在 `AccountApp.tsx` 的 `strings()`，按 `navigator.language` 二选一 |
| `reader` | ✅ 双语 | 见第 3 节，2026-12-02 补全 |
| `settings` | ✅ 双语 | 见第 2.1 节：外壳用 `L`，**设置 schema 用 `tr()`** |
| `process` | ⚠️ 仅英文 | 23 行 Vite 占位页 |
| 根 `index.html`（Nova 启动器 / home） | ✅ 双语 | 见 2.2 节：页面是纯 HTML，用 `data-i18n` 扫描 + 启动前定语言 |

## 2. 标准做法

以 `imageviewer` 为模板（`reader` 现在也是这个形状）：

```ts
// lang.ts —— 英文是源，zh 的键集必须与 en 完全一致
const en = {
  title: 'Bookshelf',
  recentCount: '{count} recently read',
};
type Strings = typeof en;
const zh: Strings = { title: '书架', recentCount: '{count} 本最近阅读' };

export const L: Strings = { ...en };
export function applySystemLanguage(locale: string) { Object.assign(L, /^zh([-_]|$)/i.test(locale) ? zh : en); }
export function fmt(t: string, v: Record<string, string | number>) {
  return t.replace(/\{(\w+)\}/g, (w, k: string) => (k in v ? String(v[k]) : w));
}
```

```ts
// main.tsx —— 首帧之前定语言，避免英文闪一下
async function bootstrap() {
  try { applySystemLanguage(await getSystemLanguage()); } catch { /* 英文兜底 */ }
  createRoot(document.getElementById('root')!).render(<StrictMode><App /></StrictMode>);
}
void bootstrap();
```

语言来自宿主 `get_system_language`，**不是** `navigator.language`（`account` 用的是后者，属于历史写法，新页面不要跟）。

### 2.0 语言的优先级：设置 > 系统

```
settings 页面改 Display Language
  └ WebAppMsgHander::OnJs2C_SetSetting('language')
      └ ApplyUiLanguageSetting()   // 'zh'→"zh-CN", 'en'→"en-US", 其它→""（跟随系统）
          └ SetUiLanguageOverride(code)          // PrettyUtils/messageroute/AppHandlers
              └ get_system_language 先返回它，为空才 GetUserDefaultUILanguage()
```

- `language` 设置项的取值：`system`（默认）/ `en` / `zh`。`system` 表示跟随 Windows UI 语言，和原生界面 `AppImpl::ApplyLanguage()` 的规则一致（原生侧早就是"非 en/zh 就跟随系统"）。
- 默认设置模板 `projects/PrettyRes/json/setting_new.json` 里是 `"language": "system"`。
- override 在每个 `WebAppMsgHander` 构造时刷新一次（web app 先创建、页面后导航，时机正好），改设置时再刷新一次；**已打开的页面不会跟着变**，需要重开页面/重启（设置项本身也标了"需要重启"）。
- 注意：老安装的 `setting_new.json` 里是 `"language": "en"`，升级后会真的按英文渲染 web app（原生界面此前就已经是英文），想恢复跟随系统需要在设置里选"跟随系统"。

### 2.1 schema 型页面用 `tr()`，不要把语言烘进数据

`settings` 的设置项是一张模块级常量表（`settingsStore.ts` 的 `defaultCategories`，约 60 条 label/description）。这种"数据表"不适合 `L.xxx`：条目标签是数据的一部分，而且模块级常量在 `applySystemLanguage()` 之前就求值了。

做法是**数据保持英文不动**，渲染时翻译：

```ts
// lang.ts
const zhText: Record<string, string> = {
  Theme: '主题',
  'Choose the editor color theme': '选择编辑器配色主题',
  // ...
};
let chinese = false;
export function applySystemLanguage(locale: string) {
  chinese = /^zh([-_]|$)/i.test(locale);
  Object.assign(L, chinese ? zh : en);   // 外壳文案
}
export function tr(text?: string): string {
  if (!text) return '';
  return chinese ? (zhText[text] ?? text) : text;
}
```

```tsx
// 渲染点（SettingsContent / SettingsSidebar）
<h1>{tr(category.label)}</h1>
<span>{tr(group.label)}</span>
<label>{tr(item.label)}</label>
{tr(option.label)}
```

好处：`settingsStore.ts` 除了把 5 处中文改成英文源之外**一行没动**，也不用担心模块级求值顺序；漏翻只会回退成英文，不会崩。代价是以英文原串为键，改英文文案时翻译会静默失效。

### 2.2 纯 HTML 页面（Nova 启动器）

`index.html` 不经过打包器，没有 TS，字典直接写在内联脚本里：

```js
const T = { zh: {...}, en: {...} };
const LANG = { code: "zh" };
function t(key, vars) { ...替换 {name}... }

function applyI18n() {
  document.documentElement.lang = isEn() ? "en" : "zh-CN";
  document.querySelectorAll("[data-i18n]").forEach((el) => el.textContent = t(el.getAttribute("data-i18n")));
  document.querySelectorAll("[data-i18n-ph]").forEach((el) => el.placeholder = t(el.getAttribute("data-i18n-ph")));
  document.querySelectorAll("[data-i18n-aria]").forEach((el) => el.setAttribute("aria-label", t(el.dataset.i18nAria)));
  document.querySelectorAll("[data-i18n-title]").forEach((el) => el.setAttribute("title", t(el.dataset.i18nTitle)));
}
```

三个注意点：

1. **标记里保留中文原文**，`applyI18n()` 覆盖它 —— 好处是没启用 JS 时页面仍可读，diff 也小。
2. **带图标的按钮**要单独包一层 `<span data-i18n>`，否则 `textContent` 会把 svg 冲掉。
3. **启动前先把 `html` 藏起来**（`<html class="i18n-pending">` + `html.i18n-pending body{visibility:hidden}`），语言确定后 `init()` → 再移除类。`visibility:hidden` 而不是 `display:none`，因为 `init()` 里要量元素尺寸。`detectLang()` 里给 `invoke` 套了 `Promise.race(..., 1500ms)` 兜底，宿主不回应也不会让页面永久隐藏。

数据（`APPS` 表）本来就带 `en` / `catEn`，显示时走 `appName()` / `appCat()`（`en` 里是小写关键词，显示前 title-case，`gifrecorder` 单独映射成 "GIF Recorder"）。AI 的意图正则同时匹配中英文关键词（`打开|open|launch`、`总结|summar|overview` …），所以两种界面语言下都能用。

## 3. 踩过的坑

| 坑 | 现象 | 正解 |
|---|---|---|
| 模块级常量捕获 `L.xxx` | 无论系统语言是什么，永远是英文 | 常量里存 **key**，渲染时再取：`{ key: 'themeLight', ... }` → `L[t.labelKey]`。模块加载早于 `applySystemLanguage()` |
| `zh` 少一个键 / 多一个键 | `tsc` 报 `Property 'x' is missing`（`zh: Strings` 就是为此） | 两个对象必须同步增删 |
| 同一对象里键名重复 | `TS1117: An object literal cannot have multiple properties with the same name` | 语义不同就换名（书架搜索框 `searchPlaceholder` vs 查找面板 `findPlaceholder`） |
| `fmt` 与页面内已有的同名函数冲突 | `TS2440: Import declaration conflicts with local declaration of 'fmt'` | 别名导入：`import { L, fmt as fmtText }` |
| 拆成两段 HTML 的句子 | 中英语序不同，硬拼会别扭 | 整句做成模板：`'Found {count} in {scope}'`，不要 `'找到' + n + '处'` |

## 4. 不该翻译的东西

这些是**数据**而不是界面文案，两种语言下都保持原样：

- 示例书正文 `sampleBookText`（中文小说节选，700+ 字）；
- 示例书名 `星海拾遗`：它参与 `stableId('星海拾遗|' + len)`，是书架记录的存储 key，改了会让旧进度对不上；
- 字体名 `宋体 / 雅黑 / 黑体 / 楷体 / 仿宋`（`types.ts` 的 `FONT_OPTIONS`）：中文字体名，和 "Times New Roman" 不翻译同理。

## 5. 待办

1. `process`：等真正实现时再做；
3. `get_system_language` 已改为优先读 `language` 设置项（见 2.0）。剩下的小尾巴：切换后已打开的页面要重开才变，可以考虑在 `OnJs2C_SetSetting` 里直接 reload 所有 webview。

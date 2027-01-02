# 拖放（Drag & Drop）支持方案：FileDirTreeApp / NotebookApp

> 本文描述当前工作区的实现（行号以写作时为准），目标是把「树内拖文件到另一个目录」和「拖文件到别的 App（如 CmdApp）」两条链路做通。  
> 框架侧源码在 `d:/work/zprettyui/3rdparty/elements/lib`（不在本仓库）。

---

## 0. 结论先行

| 场景                       | 今天的行为                             | 缺什么                                         |
| ------------------------ | --------------------------------- | ------------------------------------------- |
| 1. 文件从 A 目录拖到 B 目录（同一棵树） | **完全不可用**。按住左键拖动没有任何反应            | `TreeView` 没有拖出（source），也没有接收（target）       |
| 2. 拖到 CmdApp 打路径         | **半可用**，且只在「Cmd 作为文档页签且处于激活状态」时可用 | 接收端按「当前激活的文档页签」分发，而不是按鼠标落点；底部的 Cmd 控制台永远收不到 |

两条链路的接收端（OLE drop target、`view` 分发、`win_dropfiles` 兜底）**已经存在并且是通用的**，缺的是 `TreeView` 这个元素没有加入协议，以及 `EditorView` 没有加入协议。

推荐做法：**全链路统一走 OLE 拖放**（source 用 `DoDragDrop` + `CF_HDROP`，target 用元素的 `event_drop`），不要另写一套内部拖拽。这样「树内移动」「拖到同窗口别的 App」「拖到 Explorer/记事本」共用一份代码，`ListView`/`ExplorerApp` 也已经把 source 侧走通过一遍。

---

## 1. 框架现有的拖放链路

### 1.1 接收：窗口级 OLE DropTarget 已经注册好

`NativeWindow::CreateNativeWindow`（`NativeWindow.cpp:241`）：

```cpp
DragAcceptFiles(_window, FALSE);                    // 关掉 WM_DROPFILES 老通道
_dropTarget = new NativeWindowDropTarget(this);
RegisterDragDrop(_window, _dropTarget);             // 整个窗口一个 IDropTarget
```

`NativeWindowDropTarget`（`NativeWindow.cpp:61`）不做任何业务判断，四个回调都先转给 view：

| OLE 回调      | 转给                    | 说明                      |
| ----------- | --------------------- | ----------------------- |
| `DragEnter` | `view::on_drag_enter` | 失败才退回「有没有 CF_HDROP」的粗判断 |
| `DragOver`  | `view::on_drag_over`  | 同上                      |
| `DragLeave` | `view::on_drag_leave` |                         |
| `Drop`      | `view::on_drop`       | 失败才走 `win_dropfiles` 兜底 |

`POINTL` 在这里被换成 DIP 坐标（`get_ddp`：`ScreenToClient` 后除以 `get_scale_for_window`）。

### 1.2 view 分发：三道硬门槛

`view::on_drag_enter/on_drag_over/on_drag_leave/on_drop`（`view.cpp:884/907/939/953`）用 `hit_test(pt, element::event_drop)` 找落点元素，然后直接调 `element->notify(...)`，用 `eop.return_code == element_ret_success` 判断「这个元素认领了」。

命中一个元素要同时满足三条（`element.cpp:219`、`element.hpp:67`）：

```cpp
if (!isVisible() || !_region.includes(p) || !is_enabled()) return nullptr;   // 1 可见且在区域内
for (child...) if (childHit) return childHit;                                 // 2 子节点优先
if ((mouse_interact() & mouse_click) && (get_event_ability() & event_type))   // 3 两个位都要有
    return this;
return nullptr;
```

|   |   |
| - | - |

- `TreeView` 满足第 3 条的 `mouse_interact() & mouse_click`（`TreeView.h:56` 返回 `mouse_focus | mouse_click`）；
- **但不满足 `get_event_ability() & event_drop`**：默认实现就只返回 `event_mouse`（`element.hpp:67`）。

所以今天**只有 `webview` 参与拖放接收**（`webview.cpp:160` 才 override 了 `get_event_ability`），文件树和笔记树被 `hit_test` 直接跳过。

`event_para` 里带的是什么（`base_view.hpp:248`）：

```cpp
point   pt   = {};      // DIP 坐标（注意：on_drag_* 里没有赋值！）
void*   point = nullptr; // 实际是 Win32DragDropParams*
```

`view::on_drag_enter/over/drop` 只赋了 `para.point = info`，**没有赋 `para.pt`**。`Win32DragDropParams`（`projects/PrettyUtils/ui/dragdrop/ZwDataObject.h`）里是 **屏幕像素**：

```cpp
struct Win32DragDropParams {
    void *pDataObj;            // IDataObject*
    unsigned long grfKeyState;
    long long pt_x, pt_y;      // POINTL，屏幕坐标
    unsigned long *pdwEffect;  // 想要什么效果就写回这里
};
```

元素侧必须自己 `ScreenToClient` + `/get_scale()` 换算，这一条是最容易踩的坑。

### 1.3 兜底通道：`win_dropfiles`

元素都不认领时，`NativeWindowDropTarget::Drop` 自己解 `CF_HDROP`，然后 `PostUITask` 一条 `win_dropfiles` 事件（`para.custom_paras[0]` 是 `std::vector<std::wstring>`，`para.pt` 是 DIP 坐标）。

`PrettyTextContainer.cpp:1622` 处理它：

```cpp
if (0 < _editorApps[_editorCardView->selected()]->Invoke(EditorAppCmd_DropFiles, notifyParas))
    return;                                  // 只问「当前激活的文档页签」
for (auto& filePath : filePaths) OpenFile(filePath);   // 否则当文档打开
```

`CmdApp::Invoke`（`CmdApp.cpp:824`）就是唯一的消费者：落点在编辑区内 → 把路径写进终端（按 Ctrl 会加引号）。

**关键问题**：`_editorApps` 只装文档页签。底部的 Cmd 控制台是 `CreateBottomConsoleCmdApp` 里 `_buttom_tab_view->add_item(...)`（`PrettyTextContainer.cpp:1824`）挂进去的，**不在 `_editorApps` 里**。所以「拖到下面的终端」今天一定落到 `OpenFile()`——变成新开一个文档页签。

### 1.4 拖出：只有 ListView 实现了

`ListView`（`ListView.cpp:342/426`）是完整范例，`TreeView` 里 `drag()` 甚至被注释掉了（`TreeView.h:59`）：

```cpp
// click 里记下按下的行和位置
_dragRow = index; _dragStart = btn.pos;

// drag 里过阈值后起 OLE 拖放
if (std::fabs(btn.pos.x - _dragStart.x) < GetSystemMetrics(SM_CXDRAG) &&
    std::fabs(btn.pos.y - _dragStart.y) < GetSystemMetrics(SM_CYDRAG)) return;

IDataObject* data  = CreateFileDataObject(paths, false);   // CF_HDROP + 首选效果
IDropSource* source = nullptr; CreateDropSource(&source);
DoDragDrop(data, source, DROPEFFECT_COPY | DROPEFFECT_MOVE, &effect);
_client->OnDragFinished(effect);                            // MOVE 时刷新列表
```

消费侧：`ExplorerApp::GetDragPaths`（`ExplorerApp.cpp:1506`）、`OnDragFinished`（:1583）、`CopySelection`/`PasteSelection`（:1591/:1673）。

`view::drag`（`view.cpp:642`）是按 `_mouse_track_id` 分发（光标当前所在元素），不是 `hit_test`，这也是 `TreeView` 只要加一个 `drag()` override 就能被调用到的原因。

### 1.5 可以直接复用的零件

| 零件                                                   | 位置                                                          | 用途                                    |
| ---------------------------------------------------- | ----------------------------------------------------------- | ------------------------------------- |
| `CreateFileDataObject(paths, cut)`                   | `ZwFileClipboard.cpp:18`                                    | 造 shell data object（绝对 PIDL，跨目录选择也成立） |
| `CreateDropSource(&src)`                             | `ZwDropSource.cpp:118`                                      | `IDropSource`，Esc 取消、松手落点             |
| `PasteFileClipboard(folder, hwnd)`                   | `ZwFileClipboard.cpp:98`                                    | `IFileOperation` 复制/移动，带系统进度、冲突、撤销    |
| `ZwIocpDirectoryChanges`                             | 递归 `ReadDirectoryChangesW`（`ZwIocpDirectoryChanges.cpp:98`） | `FileDirTreeApp` 已经在用，磁盘真的变了树自己会补     |
| `NotebookOp` + `ImplAddOp/ImplDeleteOp/ImplRenameOp` | `NotebookApp.cpp:2022/2128/2199`                            | 笔记树的「本地 + 云」一致操作，改造成 Move 的基础         |

---

## 2. 两个 App 的差距

### 2.1 场景 1（A → B）

今天按住文件行拖：`TreeView::drag` 不存在，`element::drag` 是空实现，所以没有任何反馈，松手也不发生任何事。

要做的事其实是三块，缺一不可：

1. **source**：把选中的节点变成路径列表，起 `DoDragDrop`；
2. **target**：落点行 → 目标目录（文件行 → 它的父目录），高亮，松手后**真正移动文件**；
3. **收尾**：磁盘变更后让树自愈。`FileDirTreeApp` 有递归 watcher，天然自愈（`FileDirTreeApp.cpp:784` 的 `OnFileDirectoryChange` 已经处理 Created/Deleted）；`NotebookApp` **没有 watcher**，必须自己做，而且云端的 key 跟着变了。

### 2.2 场景 2（拖到别的 App）

- **拖出去到外部程序**（Explorer、记事本）：只要 source 把 `CF_HDROP` 放上去就够了，外部程序自己处理，不需要任何接收代码。
- **拖到同窗口的另一个 App**（这就是 CmdApp 的情况）：OLE 会把 drop 送回我们自己的窗口，由 `hit_test` 决定谁收。今天因为 `EditorView` 不参与 `event_drop`，落到兜底通道，而兜底通道按「激活的文档页签」分发，于是：
  - Cmd 是文档页签且激活 → ⭕ 路径进终端；
  - Cmd 是底部控制台 → ❌ 变成 `OpenFile()`；
  - 光标其实在 Cmd 上、但激活的是另一个文档页签 → ❌ 路径进了那个文档的 App（多数 App 不处理 DropFiles，最后还是 `OpenFile()`）。

修法只有一个方向：**让 App 的根元素（`EditorView`）参与 `event_drop`，由命中者决定要不要认领**，把「按激活页签分发」换成「按落点分发」。`win_dropfiles` 保留作为「没人认领」的兜底。

---

## 3. 目标协议（TreeView 两端）

| 环节    | 谁做                                                       | 要点                                                         |
| ----- | -------------------------------------------------------- | ---------------------------------------------------------- |
| 按下    | `TreeView::click`                                        | 记 `_dragItem` / `_dragStart`，鼠标松开时清掉                       |
| 起拖    | `TreeView::drag`                                         | 过 `SM_CXDRAG` 阈值 → `client->GetDragPaths()` → `DoDragDrop` |
| 允许的效果 | `client->GetDragEffects()`                               | 默认 `COPY｜MOVE`；笔记本树只允许 `COPY`                              |
| 落点判定  | `TreeView` + `client->GetDropTargetItem(hitItem, paths)` | 返回目标目录节点，返回 `nullptr` = 不允许（自己、自己的子孙、过滤视图）                 |
| 高亮    | `TreeView::_pDropItem`                                   | 画一行描边，`drag_leave` / `drop` 后清空                            |
| 效果回写  | 元素写 `*params->pdwEffect`                                 | 同时 `eop.return_code = element_ret_success`，否则框架会把效果改成 COPY |
| 执行    | `client->OnDropFiles(targetDirItem, paths, move)`        | App 侧：`IFileOperation` 移动或复制 / NotebookOp 迁移               |
| 收尾    | `client->OnDragFinished(effect)`                         | `DROPEFFECT_MOVE` → 刷新                                     |

效果选择统一用 shell 的规则（Shift 移动、Ctrl 复制、否则用 source 的首选效果）：

```cpp
DWORD PickDropEffect(DWORD allowed, DWORD keyState) {
  const DWORD wanted = (keyState & MK_SHIFT)   ? DROPEFFECT_MOVE
                     : (keyState & MK_CONTROL) ? DROPEFFECT_COPY
                     : ((allowed & DROPEFFECT_COPY) ? DROPEFFECT_COPY : DROPEFFECT_MOVE);
  return allowed & wanted;
}
```

移动由 **target** 执行，source 只负责刷新——和 Explorer 的语义一致，不会出现双方各删一次。

---

## 4. 实现步骤

### 4.1 `TreeViewClient` 新增钩子（`TreeView.h`）

```cpp
// Files/folders put on the drag data object when the selection is dragged out
// (CF_HDROP). Empty means the selection is not draggable.
virtual std::vector<std::wstring> GetDragPaths() { return {}; }
virtual unsigned long GetDragEffects() { return DROPEFFECT_COPY | DROPEFFECT_MOVE; }
// Called after the drag ended: 0 = dropped nowhere / Esc, DROPEFFECT_MOVE = the target
// moved the files, so the source rows are stale.
virtual void OnDragFinished(unsigned long /*effect*/) {}
// Folder that a file drop lands in, for `hitItem` under the cursor. Nullptr rejects it.
virtual TreeBaseItem* GetDropTargetItem(TreeBaseItem* /*hitItem*/,
                                        const std::vector<std::wstring>& /*paths*/) { return nullptr; }
// The drop happened: move or copy `paths` into `targetDirItem`'s folder.
virtual bool OnDropFiles(TreeBaseItem* /*targetDirItem*/,
                         const std::vector<std::wstring>& /*paths*/, bool /*move*/) { return false; }
```

`TreeView` 新增成员（`TreeView.h`）：

```cpp
TreeBaseItem* _dragItem   = nullptr;   // row pressed with the left button
point         _dragStart  = {};
bool          _dragActive = false;
TreeBaseItem* _pDropItem  = nullptr;   // highlighted drop folder
std::vector<std::wstring> _dropPaths;  // cached at drag_enter
```

### 4.2 拖出（`TreeView.cpp`）

```cpp
void TreeView::drag(context const& ctx, mouse_button btn)
{
    scroller_base::drag(ctx, btn);
    if (_dragActive || nullptr == _dragItem || btn.state != mouse_button::left || !btn.indrag)
        return;

    if (std::fabs(btn.pos.x - _dragStart.x) < (float)::GetSystemMetrics(SM_CXDRAG) &&
        std::fabs(btn.pos.y - _dragStart.y) < (float)::GetSystemMetrics(SM_CYDRAG))
        return;

    _dragItem = nullptr;
    if (nullptr == _client) return;
    std::vector<std::wstring> paths = _client->GetDragPaths();
    if (paths.empty()) return;

    IDataObject* data = CreateFileDataObject(paths, false);
    if (nullptr == data) return;
    IDropSource* source = nullptr;
    if (FAILED(::CreateDropSource(&source)) || nullptr == source) { data->Release(); return; }

    _dragActive = true;
    DWORD effect = DROPEFFECT_COPY;
    ::DoDragDrop(data, source, _client->GetDragEffects(), &effect);
    _dragActive = false;
    source->Release();
    data->Release();
    _client->OnDragFinished(effect);
}
```

`click()` 里在左键按下并命中行之后补两行（正好在 `DoSelectItem` 之后）：

```cpp
_dragItem  = notifyItem._item;
_dragStart = btn.pos;
```

`SetTreeData()` 里必须清 `_dragItem` / `_pDropItem`（树重建后是野指针）。


### 4.3 接收（`TreeView.cpp`）

```cpp
int TreeView::get_event_ability() { return element::get_event_ability() | element::event_drop; }

void TreeView::notify(const event_para& ep, event_out_para& eop)
{
    switch (ep.event_code) {
    case drag_enter: case drag_over: case drag_leave: case notify_code::drop:
        HandleDropEvent(ep, eop);
        return;
    default: break;
    }
    element::notify(ep, eop);
}
```

```cpp
void TreeView::HandleDropEvent(const event_para& ep, event_out_para& eop)
{
    auto* params = static_cast<Win32DragDropParams*>(ep.point);
    if (nullptr == params || nullptr == _client || nullptr == _treeData) return;

    if (ep.event_code == drag_leave) {
        SetDropItem(nullptr);
        _dropPaths.clear();
        eop.return_code = element_ret_success;
        return;
    }

    if (ep.event_code == drag_enter) {                  // extract once per drag
        _dropPaths = FilePathsFromDataObject(static_cast<IDataObject*>(params->pDataObj));
    }
    if (_dropPaths.empty()) { *params->pdwEffect = DROPEFFECT_NONE; return; }

    // POINTL is in screen pixels; the tree works in DIP.
    POINT p{ (LONG)params->pt_x, (LONG)params->pt_y };
    ::ScreenToClient(get_view()->GetHostWindow(), &p);
    const float scale = get_view()->get_scale();

    TreeViewNotify notifyItem;
    notifyItem._ptCursor = { p.x / scale, p.y / scale };
    notifyItem.scroll    = GetScrollPos();
    notifyItem._rc       = _contentRect();
    if (_treeData->HitTest(notifyItem) < 0) notifyItem._item = nullptr;

    TreeBaseItem* target = _client->GetDropTargetItem(notifyItem._item, _dropPaths);
    SetDropItem(target);

    const DWORD effect = PickDropEffect(*params->pdwEffect, params->grfKeyState);
    if (nullptr == target || 0 == effect) {
        *params->pdwEffect = DROPEFFECT_NONE;
        eop.return_code    = element_ret_success;    // keep _current_drag_element routed to us
        return;
    }

    if (ep.event_code != notify_code::drop) {
        *params->pdwEffect = effect;                 // cursor: 复制 / 移动
        eop.return_code    = element_ret_success;
        return;
    }

    // The drop: on failure leave the effect alone and report "not handled" so the
    // window-level fallback can still open the file.
    if (_client->OnDropFiles(target, _dropPaths, 0 != (effect & DROPEFFECT_MOVE))) {
        *params->pdwEffect = effect;
        eop.return_code    = element_ret_success;
    }
    _dropPaths.clear();
    SetDropItem(nullptr);
}
```

高亮：`draw()` 里在现有 hover/select 填充之后加一条（`TreeView.cpp:1329` 那段旁边）：

```cpp
} else if (ppItem == _pDropItem) {
    ctx.canvas.SetColor(colors::dodger_blue);        // 或主题里的高亮色
    ctx.canvas.DrawRoundRect(back, 2);               // 只描边，不盖住选中色
}
```

`SetDropItem` 内部 `if (_pDropItem == item) return; _pDropItem = item; Invalid();`。

### 4.4 `ZwFileClipboard` 补两个函数

```cpp
// File list of a shell data object (CF_HDROP); empty when it holds no files.
PRETTYTEXT_CLASS std::vector<std::wstring> FilePathsFromDataObject(IDataObject* data);

// Moves or copies `paths` into `target_folder` through IFileOperation: shell progress,
// conflict and error UI, undoable from Explorer. `move` picks move vs copy.
PRETTYTEXT_CLASS bool MoveOrCopyFiles(const std::vector<std::wstring>& paths,
                                      const std::wstring& target_folder, HWND owner, bool move);
```

`MoveOrCopyFiles` 就是 `PasteFileClipboard` 后半段（`ZwFileClipboard.cpp:137-181`）的改写：`SHCreateItemFromParsingName` 逐条建 `IShellItem` → `IFileOperation::MoveItem/CopyItem` → `PerformOperations`。顺带两个前置判断，否则会弹系统错误框：

- 源路径的父目录已经是目标目录 → 跳过（拖到原地）；
- 目标是文件自己的子孙目录 → 拒绝（`GetDropTargetItem` 已经拦，这里兜底）。

`PasteFileClipboard` 可以不改（它走 `IShellItemArray`，还要支持归档临时目录），两者共存没有冲突。

### 4.5 `FileDirTreeApp`

```cpp
std::vector<std::wstring> FileDirTreeApp::GetDragPaths()
{
    std::vector<std::wstring> paths;
    std::vector<element_ui::TreeBaseItem*> items;
    _treeView->GetNoReferSelectItems(items);       // refer tree 会解析成 real item
    auto* root = GetOriginTreeData().GetFirstRootItem();
    for (auto* item : items) {
        if (item == root) continue;                // 根节点代表整个根目录，不参与拖
        ZwStringW buffer;
        GetOriginTreeData().GetFullPathW(item, '\\', TRUE, buffer);
        if (PathFileExists(buffer.c_str())) paths.push_back(buffer.StdString());
    }
    return paths;
}

element_ui::TreeBaseItem* FileDirTreeApp::GetDropTargetItem(
    element_ui::TreeBaseItem* hit, const std::vector<std::wstring>& paths)
{
    if (nullptr == hit) return nullptr;            // 空白区不接收
    if (_treeView->IsDisplayReferTree()) return nullptr;   // 搜索结果树：位置不连续，先不做
    auto* item = (element_ui::FileDirTreeItem*)hit->GetRealItem();

    element_ui::TreeBaseItem* dirItem = hit;
    if (item->GetType() != element_ui::FileDirTreeItemType_Dir) {
        dirItem = item->_ppParentItem;             // 落在文件行 = 落到它所在的目录
    }
    if (nullptr == dirItem) return nullptr;

    ZwStringW dirW;
    GetOriginTreeData().GetFullPathW(dirItem->GetRealItem(), '\\', TRUE, dirW);
    const std::wstring dir(dirW.StdString());

    for (const auto& path : paths) {
        if (!PathIsDirectory(path.c_str())) continue;
        std::wstring src(path);
        while (!src.empty() && (src.back() == L'\\' || src.back() == L'/')) src.pop_back();
        if (_wcsicmp(dir.c_str(), src.c_str()) == 0) return nullptr;              // into itself
        if (dir.size() > src.size() && 0 == _wcsnicmp(dir.c_str(), src.c_str(), src.size())
            && dir[src.size()] == L'\\') return nullptr;                          // into a child
    }
    return dirItem;
}

bool FileDirTreeApp::OnDropFiles(element_ui::TreeBaseItem* target,
                                 const std::vector<std::wstring>& paths, bool move)
{
    ZwStringW dirW;
    GetOriginTreeData().GetFullPathW(target->GetRealItem(), '\\', TRUE, dirW);
    if (!MoveOrCopyFiles(paths, dirW.StdString(), GetView()->GetHostWindow(), move)) return false;

    // The recursive watcher adds/removes the rows for us; select the target folder so the
    // user sees where the files went.
    _treeView->DoSelectItem(target, TRUE);
    _treeView->Invalid();
    return true;
}
```

`OnDragFinished(effect)`：`DROPEFFECT_MOVE` 时 `_treeView->Invalid()` 即可，watcher 会补行。**只有一种情况需要额外处理**：源目录不在当前监视的根下面（例如从 Explorer 拖进来，或 `_currentRootPath` 为空时）——那时 watcher 收不到事件，得对目标目录节点做一次定向补齐（把 `OnFileDirectoryChange` 的 Created 分支抽成 `InsertChildByPath(parentItem, fileName)` 复用）。

### 4.6 `NotebookApp`

比文件树多三件事：没有 watcher、云端 key 跟着变、拖出去只能复制。

**(a) 拖出只允许 COPY**（否则拖到 Explorer 移动走后，云端还在，下一轮同步会把文件「复活」）：

```cpp
unsigned long NotebookApp::GetDragEffects() { return DROPEFFECT_COPY; }
```

`GetDragPaths` 与文件树相同（根节点用 `GetNotebookRootPath()` 过滤掉）。

**(b) 接收：新增 `ImplMoveOp`**，语义是「本地 MoveFile + hash cache 改名 + 云端旧 key 删、新 key 传 + 树上重挂」，完全可以照 `ImplRenameOp`（`NotebookApp.cpp:2022`）的顺序抄，只把「改名」换成「换父目录」：

```cpp
void NotebookApp::ImplMoveOp(NotebookOp& op, element_ui::TreeBaseItem* targetDir)
{
    // 1 resolve old/new paths
    ZwStringW oldW;  GetOriginTreeData().GetFullPathW(op.realItem, '\\', TRUE, oldW);
    ZwStringW dirW;  GetOriginTreeData().GetFullPathW(targetDir->GetRealItem(), '\\', TRUE, dirW);
    const std::wstring oldPath(oldW.StdString());
    const std::wstring leaf(ZW_UTF2W(op.realItem->_text));
    const std::wstring newPath(std::wstring(dirW.StdString()) + L"\\" + leaf);
    if (_wcsicmp(oldPath.c_str(), newPath.c_str()) == 0) return;

    // 2 local move first: the cloud side must not run when the move failed
    if (!MoveFile(oldPath.c_str(), newPath.c_str())) return;

    const std::wstring notePath = GetNotebookRootPath() + L"\\";
    const int rootLen = (int)notePath.length();
    const std::string oldRel = FormatPathA(ZW_W2UTF(oldPath).substr(rootLen));
    const std::string newRel = FormatPathA(ZW_W2UTF(newPath).substr(rootLen));

    // 3 bookkeeping: forget the stale base at the new key, move the hash cache
    ForgetVersions(notePath, newRel, op.isDir);
    ForgetVersions(notePath, oldRel, op.isDir);
    RenameHashCache(notePath, oldRel, newRel, op.isDir);

    // 4 cloud: delete the old keys, upload the new ones as "create only"
    NotebookOp del; del.isDir = op.isDir; del.syncCloud = true; del.syncFile = false;
    del.syncTreeView = false; SetNotebookOpItem(del, op.realItem); ImplDeleteOp(del);
    //  ... same upload loop as ImplRenameOp (GetFilesRecursive + UploadEditedFile(CreateOnly))

    // 5 tree: re-parent instead of delete+insert, so the moved folder keeps its children
    element_ui::TreeBaseItem* moved = element_ui::TreeBaseItem::TakeItem(op.realItem);
    if (nullptr != moved) {
        element_ui::TreeBaseItem::AddChildItem(moved, targetDir->GetRealItem(), nullptr, FALSE);
        element_ui::TreeBaseItem::SetExpanded(targetDir->GetRealItem(), TRUE);
        _treeView->DoSelectItem(moved, TRUE);
        _treeView->Invalid();
    }
}
```

**为什么树上必须重挂而不是「删行 + 插入新行」**：这棵树是 `LocalFileDirTreeDataSource` 一次性铺开的（`TreeBaseItem::SetExpanded` 只做 wrap/unwrap，没有懒加载，`TreeBaseItem.cpp:274`），删掉一个目录行会连它的子节点一起丢。`TakeItem` + `AddChildItem` 会调 `SetLevel` 递归修正层级并 `OnInsertItem` 修高度，是现成的正确做法。

**(c) `GetDropTargetItem`** 与文件树相同，额外加两条拒绝：`_treeView->IsDisplayReferTree()`（搜索视图）时整体不接收；目标不是目录时不允许。


### 4.7 场景 2：让 `EditorView` 参与 `event_drop`

`EditorView::notify`（`EditorView.cpp:1266`）已有转发结构，补上 drop 分支即可：

```cpp
int EditorView::get_event_ability() { return element::get_event_ability() | element::event_drop; }

void EditorView::notify(const event_para& ep, event_out_para& eop)
{
    if (ep.event_code == drag_enter || ep.event_code == notify_code::drop) {
        auto* params = static_cast<Win32DragDropParams*>(ep.point);
        if (nullptr != params && nullptr != GetEditorApp()) {
            POINT p{ (LONG)params->pt_x, (LONG)params->pt_y };
            ::ScreenToClient(get_view()->GetHostWindow(), &p);
            const float scale = get_view()->get_scale();

            if (ep.event_code == drag_enter) {          // accept the drag; decide on drop
                *params->pdwEffect = DROPEFFECT_COPY;
                eop.return_code    = element_ret_success;
                return;
            }

            InvokeParas paras;
            paras.paras.push_back(FilePathsFromDataObject(static_cast<IDataObject*>(params->pDataObj)));
            paras.pt = { p.x / scale, p.y / scale };
            if (0 < GetEditorApp()->Invoke(EditorAppCmd_DropFiles, paras)) {
                *params->pdwEffect = DROPEFFECT_COPY;
                eop.return_code    = element_ret_success;
                return;
            }
            // Not handled (e.g. a text editor): report failure so the window fallback
            // still opens the file as a document.
            return;
        }
    }
    if (ep.event_src_id == EditorAppNotify_ViewContextMenu) {
        AppImpl::Singleton().HandleContextCmd(GetEditorApp(), (int)ep.lp);
    }
}
```

这一步同时解决三件事：

1. 底部 Cmd 控制台能收到路径（按落点分发，不再看激活页签）；
2. 光标在 Cmd 上但激活的是别的文档时，路径不会串到别的 App；
3. 其它 App 只要实现 `EditorAppCmd_DropFiles` 就能自己决定（返回 0 = 不认领，仍按旧逻辑打开文件）。

`CmdApp::Invoke` 现有实现（`CmdApp.cpp:824`）不需要改，它已经在检查落点是否落在编辑区内，并按 Ctrl 决定是否给路径加引号。

`PrettyTextContainer` 的 `win_dropfiles` 兜底建议保留原样，作为「空白区 / 标题栏落文件」的 `OpenFile()` 通道。

---

## 5. 坑（按踩到的概率排序）

| 坑                              | 说明                                                                                                             |
| ------------------------------ | -------------------------------------------------------------------------------------------------------------- |
| `para.pt` 在 drop 事件里没赋值        | `view::on_drag_*` 只给了 `para.point`；坐标得从 `Win32DragDropParams` 取，且是**屏幕像素**，要 `ScreenToClient` + `/get_scale()` |
| 不回 `element_ret_success`       | `view::on_drag_over` 返回 false 时，`NativeWindowDropTarget` 会把效果强行改成 `DROPEFFECT_COPY`，光标永远显示「复制」，甚至显示可放下而实际不支持   |
| 忘了 `get_event_ability`         | 只加 `notify` 分支不够，`hit_test` 根本不会返回这个元素（默认只 `event_mouse`）                                                      |
| `_pDropItem` / `_dragItem` 野指针 | `SetTreeData()`（搜索过滤、刷新根目录）必须清零                                                                                |
| 双向删除                           | 移动只能由 target 执行，source 在 `OnDragFinished` 里**只刷新**，否则文件被删两次                                                    |
| 笔记本拖到 Explorer                 | 必须只给 `DROPEFFECT_COPY`，MOVE 会让本地消失、云端残留，下一轮同步复活                                                                |
| 笔记本树「删行 + 插行」                  | 会丢整棵子树（没有懒加载），要用 `TakeItem` + `AddChildItem`                                                                   |
| 拖进自己的子孙目录                      | shell 会报错或做出诡异结果，必须在 `GetDropTargetItem` 里拦                                                                    |
| 拖到原地（父目录就是目标）                  | `IFileOperation` 会弹「已在同一位置」，先跳过                                                                                |
| 搜索结果树（refer tree）              | 行位置不连续、同名的 refer item 指向 real item，拖放语义模糊；建议直接不接收                                                              |
| 跨卷移动                           | `IFileOperation::MoveItem` 自己处理；但 `NotebookApp` 用 `MoveFile` 只适合同卷，跨卷要换成 `MoveOrCopyFiles`                     |
| 只读 / 被占用 / UAC                 | 交给 `IFileOperation` 的系统 UI，不要自己弹 MessageBox                                                                    |
| OLE 未初始化                       | 已有 `OleInitialize(nullptr)`（`main.cpp:140`），不需要额外处理；但**不要在 worker 线程起拖放**                                      |
| 多选                             | `GetDragPaths` 返回多条即可，`IFileOperation` 循环入队；`_hitTestPos == 1`（三角展开区）按下时不要起拖                                   |

### 5.1 实测踩到的两个（已修）

| 现象 | 原因 | 修法 |
|---|---|---|
| 拖出去松手后，某一行的高亮一直留着 | `view::on_drag_leave` 构造事件时**没有赋 `para.point`**（只有 enter/over/drop 赋了），元素里"先判 params 再处理 leave"的写法会把 leave 直接丢掉 | `TreeView::HandleDropEvent` 把 `drag_leave` 分支提到判空之前；`TreeView::drag` 在 `DoDragDrop` 返回后再清一次 `_pDropItem` |
| 拖到外部程序后整窗 hover 失效（tooltip、hover 高亮、光标都不动，点还能用） | `DoDragDrop` 的模态循环吞掉了 `WM_LBUTTONUP`，`NativeWindow::_isDraging` 停在 `true`，之后每个 `WM_MOUSEMOVE` 都走 `view::drag()` 而不是 `on_cursor()` | `TreeView::drag` / `ListView::drag` 在 `DoDragDrop` 返回后 `PostMessage(hwnd, WM_LBUTTONUP, 0, 客户端坐标)` 把这次松开补给窗口复位标志；两个元素对 `down == false` 的 `click()` 都只做收尾（`ListView` 只调 `OnScrollEnd`、`TreeView` 只清 `_dragItem`），不会误触发选中 |
| 拖到桌面后文件已经移走了，`FileDirTreeApp` 里的行还在 | 这个树的刷新依赖目录监视器，而监视器靠 `OnIdle` 泵；OLE 拖放期间以及焦点在别的窗口时 idle 不跑，事件一直积在队列里 | `GetDragPaths()` 记住本次拖出的路径（`_dragOutPaths`），`OnDragFinished(DROPEFFECT_MOVE)` 时逐条 `PathFileExists`，已消失的行直接 `DeleteItem`；监视器之后补发的删除事件是"找不到就跳过"，不会重复删 |

### 5.2 根治方案：在 `QueryContinueDrag` 里让窗口复位拖动状态（未采用）

上面第二条是**工程内的绕过**：伪造一条 `WM_LBUTTONUP`。语义上正确，但本质是"骗"窗口。框架侧的正解是让拖放源在拖放结束的那一刻**主动通知**窗口，由窗口自己清 `_isDraging`。

#### 为什么选 `QueryContinueDrag`

`IDropSource::QueryContinueDrag` 是 OLE 唯一会在拖放过程中回调"源"的地方，`DoDragDrop` 的模态循环就是在它返回 `DRAGDROP_S_DROP`（松开）或 `DRAGDROP_S_CANCEL`（Esc）后结束的。也就是说：

```
DoDragDrop 开始 ──▶ QueryContinueDrag(S_OK) × N ──▶ QueryContinueDrag 返回 DROP/CANCEL
                                                              │
                                                              ├─ OLE 吃掉 WM_LBUTTONUP
                                                              └─ OLE 退出模态循环 → DoDragDrop 返回
```

在返回 DROP/CANCEL 之前置位，是**最早且覆盖 Esc** 的时机；而 `DoDragDrop` 返回之后再补，已经晚了一步（当前方案就是在这里补的）。

#### 需要的三处改动

**① 框架：`host/windows/NativeWindow.h`**

```cpp
// Resets the "left button is down" state the window tracks for drag routing. Called by a
// drag source when its OLE loop ends, because that loop swallows WM_LBUTTONUP.
// 鼠标捕获不用管：DoDragDrop 结束时会触发 WM_CAPTURECHANGED，_captureWindow 已被复位。
void SetDragging(bool state) { _isDraging = state; }
```

**② 框架：`window` 与 `view` 两层转发**

`view::_window` 的类型是 `window*`（`window.hpp` 里那层壳，内部持 `NativeWindow* _nativeWindow`），所以要两跳：

```cpp
// window.hpp — class window 里加一个方法
void set_dragging(bool state);

// window 的实现处
void window::set_dragging(bool state) { if (nullptr != _nativeWindow) _nativeWindow->SetDragging(state); }

// include/elements/view.hpp + src/view.cpp
void set_dragging(bool state);
void view::set_dragging(bool state) { if (nullptr != _window) _window->set_dragging(state); }
```

**③ 我们侧：`ZwDropSource` 加一个结束回调**

`ZwDropSource` 在我们仓库里（`projects/PrettyUtils/ui/dragdrop/`），改起来比框架方便。注意它现有的 `_binderQueryContinueDrag` 是 `zwbind2<int,BOOL,DWORD>`，只能 `bindfun(自由函数/成员函数)`，塞不进 lambda，所以新增一个 `std::function` 字段更省事：

```cpp
// ZwDropSource.h
std::function<void(bool cancelled)> _onDragEnd;   // 松手 / Esc

// ZwDropSource.cpp
HRESULT __stdcall ZwDropSource::QueryContinueDrag(BOOL fEscapePressed, DWORD grfKeyState)
{
    if (fEscapePressed == TRUE) {
        if (_onDragEnd) _onDragEnd(true);
        return DRAGDROP_S_CANCEL;
    }
    if ((grfKeyState & MK_LBUTTON) == 0) {
        if (_onDragEnd) _onDragEnd(false);
        return DRAGDROP_S_DROP;
    }
    _binderQueryContinueDrag.callfun(fEscapePressed, grfKeyState);
    return S_OK;
}
```

调用侧（`TreeView::drag` / `ListView::drag`）起拖前挂上，`PostMessage` 那段整体删掉：

```cpp
view* hostView = get_view();
auto* zwSource = static_cast<ZwDropSource*>(source);   // CreateDropSource 造的就是它
if (nullptr != hostView) {
    zwSource->_onDragEnd = [hostView](bool) { hostView->set_dragging(false); };
}
::DoDragDrop(data, source, effects, &effect);
```

#### 还有个更省事的变体：由接收方兜底

`IDropTarget::Drop` 和 `IDropTarget::DragLeave` 一定会在拖放结束时被调用（落在窗口内 → Drop；拖出窗口在别处松手 → DragLeave；窗口内按 Esc → DragLeave）。所以框架里也可以只在 `NativeWindowDropTarget` 这两处各加一行：

```cpp
// NativeWindow.cpp, Drop() 与 DragLeave() 里
_owner->SetDragging(false);
```

优点是**不需要源配合**，连 `ZwDropSource` 都不用改，任何第三方拖动源（从 Explorer 拖进我们窗口）结束后窗口状态也一致。

代价是**时机略早**：`DragLeave` 是在光标离开窗口（或窗口内按 Esc）那一刻发的，此时鼠标键可能还按着；`_isDraging` 提前清掉后，若用户拎着文件又回到窗口内，这一次拖放不会再走 `element::drag` 路由（拖放本身已由 OLE 结束，实际影响仅限于 hover 刷新）。而 `QueryContinueDrag` 返回 `DRAGDROP_S_DROP/CANCEL` 才是"真正结束"的信号，语义更准。

#### 为什么不现在切

| | 补发 `WM_LBUTTONUP`（现行） | `QueryContinueDrag` + `set_dragging` |
|---|---|---|
| 改动范围 | 工程内 2 个 cpp | 仓库外 fork（2 处）+ PrettyUtils（2 处）+ 2 个调用点 |
| 正确性 | 靠"元素对 `down==false` 的 click 只做收尾"这一前提 | 语义正确，无假消息 |
| 失败方式 | 无（纯消息） | fork 未同步 → `set_dragging` 不存在，编译期报错（不会静默） |
| 维护成本 | 每个新拖动源都要自己补这段 | 一次改完，所有源共享 |

当前选择绕过的原因只有一个：`elements` fork 不在本仓库（`d:/work/zprettyui/3rdparty/elements/lib`），改它要所有构建机同步那份副本，而我们此前已经明确"不动仓库外代码"。等那份 fork 纳入统一管理（或决定把 `set_dragging` 这类小补丁单独维护）时，应当切到上面任一变体，并删掉两处 `PostMessage`。


---

## 6. 验证清单

1. 树内：文件 A→B、目录 A→B、多选 A→B，松手后行位置正确、目标文件夹被选中、文件确实移动；
2. 拖到原地（父目录）：无操作、无错误框；
3. 目录拖进自己的子孙：光标显示禁止，松手无操作；
4. Esc 取消：无任何变更，高亮消失；
5. 从树拖到 Explorer：复制（默认）/ Shift 移动，Explorer 侧效果正确；
6. 从 Explorer 拖进树的目标目录：行出现、面板可打开；
7. 拖到 Cmd 文档页签：路径进终端；Ctrl 拖入：带引号；
8. **拖到底部 Cmd 控制台**：路径进终端（今天不行，是本方案要修的重点）；
9. 拖到文本编辑器页签：仍然按旧逻辑打开为新文档页签（不被吞掉）；
10. 笔记本：树内移动后重启 App，文件在、云端 key 正确、没有重复对象；拖到 Explorer 是复制，云端不变；
11. 高 DPI（150%/200%）：落点行命中准确（验证 `get_scale()` 换算）；
12. 搜索过滤状态下拖放：不接收，且不崩；
13. **拖到外部程序/桌面松手后**：窗口 hover 仍正常（tooltip、行高亮、光标形状都能动），树上没有残留高亮；
14. 从 Explorer 列表（`ListView`）拖文件到 Explorer：同样不能出现 hover 失效。

---

## 7. 备选方案与取舍

| 方案                                                                    | 结论                                                               |
| --------------------------------------------------------------------- | ---------------------------------------------------------------- |
| 自写内部拖拽（跟踪鼠标 + `hit_test` + 松手回调）                                      | ✗ 拿不到 Explorer 互拖，且要在两处维护命中逻辑                                    |
| 复用 `TreeDataClient::CheckDragToNewParent`（`FileDirTreeClient.cpp:23`） | ✗ 它是「校验」里直接 `SHFileOperation` 真移动，还在失败时把节点 `TakeItem` 掉；语义错了，不要接 |
| 用 `SHFileOperation` 而不是 `IFileOperation`                              | △ 能用，但没有撤销栈，也没有现代冲突 UI，和不推荐                                      |
| drop 时把 `para.pt` 补进框架（改 `view.cpp`）                                  | △ 更干净，但要动框架仓库；当前做法在元素侧换算即可，零框架改动                                 |
| 笔记本拖放用「删行 + 插行」                                                       | ✗ 丢子树，见 4.6                                                      |

---

## 8. 落地顺序

1. `TreeView` 拖出 + `ZwFileClipboard::FilePathsFromDataObject`（半小时量级，立刻能让文件拖到 Explorer）；
2. `TreeView` 接收 + 高亮 + `FileDirTreeApp` 三件套（场景 1 完成，watcher 兜住收尾）；
3. `EditorView` 的 `event_drop`（场景 2 完成，改 1 个文件）；
4. `NotebookApp::ImplMoveOp` + `GetDragEffects`（最重的一块，涉及云端一致性，建议单独一轮测试）。

---

## 9. 实施记录（已落地）

上表的四步都已写进代码，本文 4.x 的骨架以本节为准。

### 9.1 改动的文件

| 文件 | 改动 |
|---|---|
| `projects/PrettyUtils/helper/ZwFileClipboard.h/.cpp` | 新增 `FilePathsFromDataObject`、`MoveOrCopyFiles`；把 `IFileOperation` 的创建/执行抽成 `CreateFileOperation` / `PerformFileOperation`，`PasteFileClipboard` 改为复用 |
| `projects/ElementUI/src/treeview/TreeView.h/.cpp` | `TreeViewClient` 新增 5 个拖放钩子；`TreeView` 新增 `drag()`、`get_event_ability()`、`notify()`、`HandleDropEvent()`、`SetDropItem()`、落点描边 |
| `projects/editor/.../file_tree/FileDirTreeApp.h/.cpp` | `GetDragPaths` / `GetDropTargetItem` / `OnDropFiles` / `OnDragFinished` + `FindItemByPath` / `RescanFolder` |
| `projects/editor/.../mvc/EditorView.h/.cpp` | `get_event_ability()` + `notify()` 的 drag_enter/drop 分支（场景 2） |
| `projects/editor/.../notebook/NotebookApp.h/.cpp` | `GetDragPaths` / `GetDragEffects`（只 COPY）/ `GetDropTargetItem` / `OnDropFiles` / `OnDragFinished` + `ImplMoveOp` |

### 9.2 落地时改掉的两个原设计

1. **默认效果改成「移动」**。原文写的是「优先用 source 的首选效果」，实施时改为和 Explorer 一致：无修饰键时优先 `DROPEFFECT_MOVE`，Shift 强制移动、Ctrl 强制复制，并且 `CreateFileDataObject(paths, cut)` 的 `cut` 也跟随这个选择（`TreeView::drag`），这样拖到 Explorer 默认也是移动。`PickDropEffect` 里加了「请求的效果不被允许时退回另一个」的分支，否则从笔记本（只允许 COPY）拖出时 Shift 会把整个 drop 判成非法。

2. **文件树的收尾不交给 watcher，而是自己挪行**。原因是一个坑：`MoveFile`/`IFileOperation` 在同一个卷内移动会产生 `RENAMED_OLD_NAME`/`RENAMED_NEW_NAME`，而 `FileDirTreeApp::OnFileDirectoryRename` 只改标题、**不换父节点**，跨目录移动会留下错误层级。所以 `OnDropFiles` 移动成功后直接 `TakeItem` + `AddChildItem` 把行挪到目标下；复制目录时用 `RescanFolder`（`SetRootPath` + `DoFindEx`）重建目标目录的子节点，因为复制的目录没有任何现成的行可以搬。watcher 之后补发的事件都是「找到就跳过」，不会重复插入。

   > 已知遗留：在 Explorer 里把文件夹拖进被监视的目录，同一路径仍然只修标题、不换父节点。要根治得让 `OnFileDirectoryRename` 在父目录变化时重挂节点（本次未改，避免动到既有重命名路径）。

### 9.3 未做编译验证

按 `AGENTS.md`，本次只做了静态检查（符号、生命周期、花括号配平），没有跑构建。


---

## 10. ExplorerApp 两侧（`ExplorerSideBarApp` 目录树 + `ExplorerApp` 列表）

两侧共用 `ExplorerModel`：路径映射统一走 `ExplorerModel::PathOfItem(item)`（**收藏组返回空**，所以它既不能拖也不能放；收藏项可能指向文件，要 `PathIsDirectory` 二次确认）；任何落盘操作完成后统一调 `ExplorerModel::RefreshAfterShellAction()` —— 浏览模式会 `LoadDrives()` 重建整棵树 + 重列当前目录，结果模式会重跑查询，所以**树和列表同时自愈，不需要各自补刷新**。

### 10.1 左侧树：`ExplorerSideBarApp`

`TreeView` 本身不用改（5.1 之后协议已经完整），只要实现 client 钩子：

| 钩子 | 行为 |
|---|---|
| `GetDragPaths()` | 选中节点 → `PathOfItem`，跳过空路径（收藏组）和不存在的路径 |
| `GetDropTargetItem(hit, paths)` | 必须是**存在的目录**；拒绝"拖进自己/自己的子孙"（文件级的 `IsSameOrInside` 判断） |
| `OnDropFiles(dir, paths, move)` | `MoveOrCopyFiles` → `RefreshAfterShellAction()` |
| `OnDragFinished(effect)` | `DROPEFFECT_MOVE` → `RefreshAfterShellAction()`（外部目标是 Explorer 时本地节点要跟着消失） |

### 10.2 右侧列表：`ListView` 新增接收端

`ListView` 原来只有拖出（`GetDragPaths` / `OnDragFinished`），现在补上接收，和 `TreeView` 同构：

```cpp
// ListViewClient 新增
struct DropTarget {
  bool accepted = false;   // 这次 drop 收不收
  int  row      = -1;      // 要高亮的行；-1 = 列表空白区
};
virtual DropTarget GetDropTarget(int hitRow, const std::vector<std::wstring>& paths);
virtual bool       OnDropFiles(int row, const std::vector<std::wstring>& paths, bool move);
```

`accepted` 和 `row` 分开是为了**允许"落空白处"也算有效落点**（Explorer 的语义：落到当前目录），此时没有行可以画框。

`ListView` 侧实现：`get_event_ability() |= event_drop`、`notify()` → `HandleDropEvent()`（与 `TreeView` 同构：`drag_leave` 先于判空处理，因为 `view::on_drag_leave` 不带参数）、`_pDropRow` 行描边（`DrawRect`，只描边不填充，避免盖掉选中色）、`SetDropRow()` 变更才重绘。

`ExplorerApp` 的语义：

| 落点 | 目标目录 |
|---|---|
| 文件夹行 | 该文件夹 |
| 文件行 / 空白区（`GetItemIndex` 对最后一行的下方返回 -1） | `ExplorerModel::CurrentFolder()` |
| 结果视图（`IsSearchView()`） | 不接收（行跨目录，无唯一目标），光标显示禁止 |

### 10.3 抽出的公共件

`projects/ElementUI/src/common/DropHelper.h`：`PickDropEffect(allowed, keyState)`。原来在 `TreeView.cpp` 的匿名命名空间里，`ListView` 也要用同一套 Shift=Cmd 语义，故提出来做成 `inline`，两处共用。

### 10.4 验证要点（Explorer）

1. 树上拖文件夹 → 资源管理器/桌面：移动（默认），外部收到后树节点消失；
2. 列表拖文件 → **树上的另一个目录节点**（同一窗口跨元素 drop）：文件进目标目录，列表刷新；
3. 列表拖到自己的空白区：落进当前目录（无操作）；
4. 列表拖到 **文件夹行**：进那个子文件夹；
5. 搜索结果视图：拖不动（`GetDragPaths` 仍可用）但放不进，光标显示禁止；
6. 拖放结束后 hover 正常（`WM_LBUTTONUP` 补发对 `ListView` 同样生效，见 5.1）。

### 10.5 拖出后的刷新：`effect` 不可信 + 不能全量重建

实测（日志）：

```
[explorer] drag finished, effect=0 gone=1
```

`D:/测试目录` 确实被移到了桌面，但目标返回的 `*pdwEffect` 是 **`DROPEFFECT_NONE`**（0）。所以"按 `DROPEFFECT_MOVE` 决定要不要刷新"这个判断根本不会成立。

**判定改成看盘**：`GetDragPaths()` 起拖时把路径记进 `_dragOutPaths`，`OnDragFinished` 里逐条 `PathFileExists`，消失的才算被移动。三种情况自然区分：移动（消失 → 处理）、复制（都在 → 不处理）、Esc 取消（都在 → 不处理）。

**处理方式改成定向删行，不再 `RefreshAfterShellAction()`**。后者会 `LoadDrives()` → `ResetTree()` 全删重建，把驱动器节点折叠再靠 reveal 展开，结果就是滚动条位置丢失 + 连续重绘抖动。

新增 `ExplorerModel::RemoveMovedNodes(gonePaths)`：

```cpp
bool ExplorerModel::RemoveNode(const std::wstring& path) {      // private
    auto* item = FindItemByPath(path);
    if (!item) return false;
    // 索引以"节点指针"和"小写路径"为键，必须整棵子树先清干净：指针被复用后会指向死路径
    // (pending 栈遍历子树，erase _pathItems / _dirHasChildren / _expandedPaths / _itemPaths)
    _treeData.DeleteItem(item);      // 高度与可视锚点由 TreeData 自己修正
    return true;
}

void ExplorerModel::RemoveMovedNodes(const std::vector<std::wstring>& gone) {
    ...
    if (changed) NotifyTreeItems();          // 注意不是 NotifyTree()
    if (当前文件夹被移走了) NavigateTo(ParentFolderOf(current));
    else                    RefreshBrowseList();
}
```

两个关键点：

1. **必须用 `NotifyTreeItems()`，不能用 `NotifyTree()`**。后者最终走到 `TreeView::SetTreeData()`，末尾有一句 `_selItems.clear()` —— 会把其它节点的选中一起清掉，正好破坏"定向删行保住状态"的初衷。`NotifyTreeItems()` 只触发 `UpdateHint()` + `refresh(tree)`。
2. 当前打开的那个目录若被移走，`RefreshBrowseList()` 会在不存在的路径上列目录（日志里那种 `list dir failed`），所以改成 `NavigateTo(父目录)`。

只有"移到了树内另一个目录"这种行需要换父节点的情况，才仍然走 `RefreshAfterShellAction()`（`gone` 为空且 `effect == MOVE`）。

### 10.6 拖入树/列表时的抖动

拖出已经平滑后，"把桌面文件夹拖进树"仍然抖。两处原因，都已处理：

**① `OnDropFiles` 里做的是全量重建**

```cpp
// 旧：LoadDrives() → ResetTree() → 折叠再 reveal，整棵树重排
ExplorerModel::Singleton().RefreshAfterShellAction();
```

改成模型层的定向更新 `ExplorerModel::ApplyDropResult(targetDir, paths)`：

```cpp
// 每一条：源路径还在吗（移动则 gone）、目标路径出现了吗（arrived）
if (!gone.empty())  RemoveMovedNodes(gone);        // 移动才有的删行，见 10.5
AddDroppedEntries(targetDir, arrived);             // 只插入新到的"文件夹"行
```

`AddDroppedEntries` 的要点：

- 树只放文件夹，文件落在列表里，所以只处理 `PathIsDirectory` 的项；
- 目标目录**没展开过**就什么都不插（首次展开会从磁盘读，天然正确）；
- 插入要按字母序：`NewEntryNode` 原本是 append（整目录加载时是"先排序、再按序插"），为此给它加了可选的 `insertBefore`，用"第一个排序大于新名字的兄弟"作插入点；
- 插完把 `_dirHasChildren[目标] = true`，否则空目录没有展开三角。

**② 落点高亮只能整块重绘（走过弯路，记下来）**

一开始想把"变了就 `refresh(_region)`"优化成只重绘变化的两行：

```cpp
if (previous && _treeData->GetItemRect(previous, rc)) view_->refresh(rc);   // ← 错的
```

结果拖过几行就叠出好几个高亮框。原因是坐标系不一致：

```cpp
BOOL TreeData::GetItemRect(TreeBaseItem* pItem, rect& rc) {
    ...
    height += _viewPort.y;      // 文档坐标
    rc.left = 0; rc.top = height; rc.right = 4096; rc.bottom = rc.top + pTmp->GetHeight();
}
```

`GetItemRect` 返回的是**文档坐标**（顶部按滚动偏移换算过，左右固定 0/4096），而 `view::refresh(rect)` 要的是**窗口坐标**。用文档矩形去 invalidate，擦掉的是错误的一条带，上一次的高亮就留在屏幕上，于是越拖框越多。

`TreeView.cpp` 里原本那些 `GetItemRect + refresh` 的代码全被注释掉（52~99 行、648 行），也是同一个坑的痕迹。

结论：`SetDropItem` / `SetDropRow` 就整块 `Invalid()` / `refresh(_region)`。树每帧都是整块重绘（背景填充本来就是注释掉的，不存在二次擦除），所以整块失效不会闪；真想只刷两行，得先在元素里算出一份窗口坐标的行矩形。

### 10.7 `effect` 不能当"发生了移动"的信号

实测：把 `租金信息表.csv` 从右边的列表拖到左边的树（正好是它自己所在的目录 `D:/doc/niu`），日志是

```
[FileDrop] skipped D:/doc/niu/租金信息表.csv: already in D:/doc/niu
[Explorer] drag finished, effect=2 gone=0
```

`effect == 2`（`DROPEFFECT_MOVE`）但**什么都没移动** —— `MoveOrCopyFiles` 把"拖回自己所在目录"当无效项跳过了。而旧代码是

```cpp
if (gone.empty() && DROPEFFECT_MOVE != effect) return;   // ← 这里放过去了
... RefreshAfterShellAction();                          // ← 全量重建 → 抖
```

于是这个空操作被当成"移动到了树内别处"，触发了一次整树重建。

`effect` 在这件事上有两种相反的错法，都不能用：

| 目标行为 | 实际返回 |
|---|---|
| 拖到桌面、真的移动了 | `DROPEFFECT_NONE`（0） |
| 拖回自己所在目录、什么都没动 | `DROPEFFECT_MOVE`（2） |

**唯一可靠的判据是盘**：`gone` 为空就表示没有任何东西离开当前视图，直接 `return`。两个 `OnDragFinished` 现在都只有"`gone` 非空 → `RemoveMovedNodes`"，不再有 `RefreshAfterShellAction()` 兜底。

空操作还要在**落点**那一侧就识别掉，否则 `ApplyDropResult` 会为一次没发生的移动去重列目录：

```cpp
const std::wstring landed = JoinPath(targetDir, LeafName(path));
const bool stayed = PathFileExists(path.c_str());
if (stayed && 0 == _wcsicmp(landed.c_str(), path.c_str())) continue;   // 拖回原地，跳过
if (stayed)  /* 复制：源还在 */ ;
else         gone.push_back(path);
if (PathFileExists(landed.c_str())) arrived.push_back(landed);
```

### 10.8 拖回原地显示"禁止"

"拖回自己所在目录"这种手势既不该执行，也不该给一个"可以放"的光标。规则只有一条：**选中的每一项都已经在目标目录里 → 拒绝**（只要有一项不在，就有事可做，照常允许，`MoveOrCopyFiles` 会跳过已到位的那几项）。

判定收在 `ZwFileClipboard` 里，和 `MoveOrCopyFiles` 的跳过条件共用一个函数，避免"提示可以放、实际被跳过"的不一致：

```cpp
// 单个：`path` 是否已经在 `folder` 里
bool IsDropIntoOwnFolder(const std::wstring& path, const std::wstring& folder) {
    const std::wstring parent = ParentFolder(path);
    if (parent.empty()) return false;                       // 盘根（C:/）没有父目录
    return 0 == ::_wcsicmp(parent.c_str(), TrimTrailingSeparator(folder).c_str());
}

// 整个选择：全部都在里面才拒绝
bool AreAllInFolder(const std::vector<std::wstring>& paths, const std::wstring& folder);
```

四处落点都用它：

| 落点 | 位置 | 拒绝方式 |
|---|---|---|
| 左侧目录树 | `ExplorerSideBarApp::GetDropTargetItem` | 返回 `nullptr` |
| 文件树 | `FileDirTreeApp::GetDropTargetItem` | 返回 `nullptr` |
| 笔记本树 | `NotebookApp::GetDropTargetItem` | 返回 `nullptr` |
| 右侧列表 | `ExplorerApp::GetDropTarget` | `accepted = false` |

元素层（`TreeView::HandleDropEvent` / `ListView::HandleDropEvent`）已经把"目标为空"翻译成 `*pdwEffect = DROPEFFECT_NONE`，所以客户端返回空/不接受，光标自然变成禁止图标，不需要额外处理。

顺带的好处：这个手势连 `OnDropFiles` 都不会进，所以"拖回原地"现在**完全没有副作用**（不重列、不重建、不抖）。

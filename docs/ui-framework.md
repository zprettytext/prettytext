# PrettyText UI 框架导读

> 本文描述当前工作区的实现，不是上游 Cycfi Elements 的文档。
> 入口类：`cycfi::elements::PrettyTextContainer`（`projects/PrettyText/PrettyTextContainer.h:57`）。
> 依赖库：一份被改造过的 Elements fork，**不在本仓库内**，见文末「关于 elements 源码」。

---

## 1. 一句话架构

PrettyText 的 UI 不是自研框架，而是 **一个被改造成「Yoga 树 + Direct2D + 多层 canvas」的 Elements fork**。
`PrettyTextContainer` 本身不是 UI 容器，而是「app 子类 + 应用装配器 + 跨子系统总线」三合一。

```
Win32 消息 ──▶ NativeWindow::WndProc ──▶ view（hit_test / layout / draw / notify）
                                             │
                                      _layers（有序）
                                             │
                                     element 树（每节点即一个 YGNode）
```

---

## 2. 三个非上游的关键设计

读上游 Elements 文档会得到错误结论，这三处必须先记住：

| 上游 Elements | 本 fork 实际 | 证据 |
|---|---|---|
| Artist / Skia canvas | **Direct2D**（`D2DCanvas` + `DirectDeviceFactory`） | `window.hpp:49`、`NativeWindow.cpp:659` |
| element 是轻量协议类 | **`element : public FlexBoxNode`**，每个控件天生持有一个 `YGNode` | `element.hpp:27`、`FlexBoxNode.h` |
| view 用 `content` 装树 | **删掉 content，改成 `_layers`**；`main_layer()` = `_layers.front()` | `view.hpp:136`、`view.cpp:493` |

推论：`h_layout` / `v_layout` 不是「项目自己写的布局引擎」，只是给 Yoga 设了 `flexDirection` 再加背景色的普通复合元素（`tile.hpp:100/128`）。`card_view`、`drag_box` 同理，都是 element 的薄包装。

---

## 3. 启动装配链

全部在 `projects/PrettyText/main.cpp` 的 `wWinMain`：

```
167  auto* view_  = new view;
168  auto* _app   = new PrettyTextContainer("PrettyText", view_);   // app 子类，持有 view 指针
178  view_->RegisterEventHandler(win_close, ...)                    // 关闭 → 隐藏到托盘；退出走 PRETTYTEXT_WM_EXIT → OnExitApp → stop()
196  auto* _win   = new window;
197  view_->set_contrainer(_win);                                   // 双向绑定
206  _win->create_window(_app->name(), pWp);                        // 建 HWND + D2D 设备
207  _app->InitView(*view_);                                        // 建 UI 树
237  _app->run();                                                   // 纯 GetMessage 循环
```

几个容易看漏的点：

- `USE_CHROME_LOOP` 在 `main.cpp:106` 定义但**默认关闭**，所以消息循环是 `app::run()` 的朴素 `GetMessage`/`DispatchMessage`（`host/windows/app.cpp:33`），不是 Chromium 的 `base::MessageLoop`。
- `set_contrainer` 是双向的：先 `window_->set_view(this)` 再存 `_window`（`view.cpp:917`）。
- `view` / `window` / `app` 三者互不拥有，且**永不释放**（`main.cpp:244` 的 delete 被注释），退出时只做 `CommonUI::DeInit()` 和设备工厂 `DeInit()`，靠进程退出兜底。

---

## 4. UI 树的结构

`InitView`（`PrettyTextContainer.cpp:745`）只有四步：`make_controls` → `RegisterMenu` → `InitEventHander` → `view_.layout_all(layout_resion::resize)`。

`make_controls`（:297）里 `view_.add_layer(nullptr)`（:299）创建**唯一的主 layer**，它就是整棵树的根：

```
layer（main_layer = _layers[0]）
├── h_layout                      make_title_bar（:113）35px 标题栏
│   ├── h_layout left             icon_label + menu_bar
│   └── h_layout cmdBar           RowReverse：close / restore / minisize + 底部栏 / 侧栏 / 上报
├── yoga_tab  _editorTabTitleBar  33px 文档页签（ElementUI）
├── h_layout  lContent            flexShrink=1
│   ├── v_layout                  左侧 40px 图标栏，5 个 SideBarItem + 一个 v_layout 弹簧
│   ├── drag_box hdrag_right      card_view _sideBarTabView，5 个侧栏 app 各占一个 tab
│   ├── drag_box hdrag_left       webview，默认 hidden
│   └── v_layout                  右侧 ColumnReverse
│       ├── drag_box vdrag_top    bottom_tab_vew，默认 200px
│       └── card_view             _editorCardView，编辑器页签内容
└── StatusBar                     ElementUI::StatusBar::Create
```

`addChild` 直接就是 `YGNodeInsertChild`，所以这棵树同时是「元素树」和「flex 布局树」，中间没有转换步骤。

---

## 5. 布局：一次 CalculateLayout + 遍历回填 region

`view::layout_all` → `layout(_layers[0], nullptr, false)` → `layer->layout(ctx, src)` → `element::layout`（`element.cpp:309`）：

```cpp
setSize(ctx.rc.width(), ctx.rc.height());                 // 根节点收缩到客户区
YGNodeCalculateLayout(_node, YGUndefined, YGUndefined, YGDirectionLTR);
for_each_element(_node, {rc.left, rc.top}, 0,
    [](element* e, rect const& bounds, int) { e->set_region(bounds); });
```

`for_each_element` 累加 `YGNodeLayoutGetLeft/Top` 得到绝对坐标，再用 `YGNodeLayoutGetWidth/Height` 组成 region 写回元素——**元素的 `_region` 是布局产物，不是它的固有属性**。

三条触发路径：

1. `WM_SIZE` → `_view->layout({w/scale, h/scale}, resion)`（`NativeWindow.cpp:342`），`resion` 区分 `max/restore/min/resize`，`min` 时 `_layers[0]->cast_visible(false)` 整棵子树隐藏（`view.cpp:255`）。
2. 局部重排 `_view->layout(ele->get_layer(), true)`——例如切换侧栏可见性（`PrettyTextContainer.cpp:1668`）。
3. 顺序变化 `layout_all(layout_resion::reorder)`——拖拽交换页签后（:767、:805）。

`layout_resion` 除了「为什么重排」，还承担「要不要重置 overlay layer 偏移」的职责（`view.cpp:288`）。

**注意 `view::layout` 有一个硬阈值**：`p.x < 300 || p.y < 400` 直接返回（`view.cpp:256`），即窗口小于最小尺寸时不重排。

---

## 6. 绘制：D2D + 脏矩形 + 子树裁剪

```
WM_PAINT → GetUpdateRect → BeginPaint → NativeWindow::DrawRect(r)
  → d2d.BeginPaint(rect) → ClipRect(scale 校正) → view::draw(rc)
     → 填背景 _bkcolor
     → _layers[0]->draw_tree(ctx)
        → element::draw_tree: if (!isVisible() || !intersects(_region, ctx.rc)) return;
                              draw(ctx); 递归子节点
     → d2d.EndPaint() → DirectDeviceFactory::Commit()
```

这是 **retained 树 + immediate 绘制**：没有独立的重排/重绘调度器，`refresh(rect)` 只是 `InvalidateRect`，真正的合并由系统的 `WM_PAINT` 完成。

### 多层（本 fork 的核心扩展）

`_layers` 中 index ≥ 1 的层**各有自己的 native canvas 和 `begin_paint/end_paint`**（`view.cpp:220`），即组合层（`element/composition_layer.h`）。`layout_all` 会在 resize / max / restore 时对它们 `adjust_offset()` 重新锚定——对话框、搜索浮层、浮动工具条就是这样叠上去的。

浮层的 visual 插在 `ZwGlobalData` 的 visual 栈顶之上（`D2DCanvas::AddToVisualTree` 用 `GetVisualStack().Top()` 当参考点），栈顶通常是最后一个 webview 的 visual。因此**长期停留的浮层必须 `SetTopVisual(true)`**（`composition_layer::show/hide` 会把自己 push/pop 进栈），否则之后弹出的右键菜单/tooltip 会插在它下面、被它整个遮住。挂起/销毁时确保走到 `hide()`，不要把 visual 句柄留在栈里。

组合层的 DirectComposition surface **只在绘制时创建**（`composition_layer::EnsureSurface` ← `begin_paint`），新 surface 要等画完才在 `end_paint` 里 `SetContent` + `Commit` 换上去。不要在 `set_region` 里重建 surface：新 surface 在首帧绘制前是空白的，提前换上去会让合成器投出一帧空层（下面的内容透出来，表现为拖动分隔线/缩放时浮层闪烁）。

对话框统一用 `cycfi::elements::modal_layer`（fork 里的 `elements/element/modal_layer.h`）：`basic_dialog`（消息框、输入框）和 `account_overlay` 都从它派生——遮罩、居中卡片、拖动、Esc、关闭时清焦点都由基类处理，卡片高度按 body 测量。派生类只实现 `create_body()`，或用 `set_body()` 在 `present()` 前交出自己的内容。

---

## 7. 事件：三条独立通道

1. **元素虚函数**：`click / key / text / scroll / cursor / hit_test`。宿主直接调 `_view->click(...)`（`NativeWindow.cpp:455`），view 做 `hit_test` 后沿 Yoga 树自顶向下找第一个 `mouse_interact()` 命中的叶子。
2. **`RegisterEventHandler(code, srcId, fn)`**：一个扁平 `std::vector<event_handler>`，`view::notify` 线性扫描，匹配规则是「code 相符且 srcId 为 0 或相等」**或**「srcId 相符且 code 为 0 或相等」（`view.cpp:358`）。`PrettyTextContainer::InitEventHander`（:1588）用 `(0, control_id)` 或 `(event_code, 0)` 二元组挂了 20+ 个 handler。
3. **`element::notify` / `get_cmd` / `set_cmd`**：控件级协议。`view::notify` 先按 `dest_control_id` 精确投递，返回非 `element_ret_none` 就短路。

**坑**：`RegisterEventHandler` 对相同 `(code, id)` 是**覆盖而不是追加**（`view.cpp:86`）。

### 7.1 焦点与 Tab 切换

> **当前状态：Tab 焦点切换已注释禁用**（`view.cpp:750`、`view.cpp:781` 的 `tab_press` 与兜底块）。原因是没有绘制焦点状态，切换后用户看不到反馈。下面记录的是现成机制，重新启用前必须先补焦点可视化（主题里已有 `FocusBorder` 色值，但无绘制代码消费）。

焦点状态在 `view` 上：`_focus_id`（当前控件 id）、`_focus_request`（请求优先级）、`_focus_stack`（浮层 push/pop）。`set_focus()`（`view.cpp:475`）先做优先级门禁 `req < _focus_request` 检查，再走 `transform_focus()` 转接，然后对旧焦点 `end_focus()`、对新焦点 `begin_focus()`。`get_context()` 把 `_focus_id` 写进 `ctx.focus_id`，所以 `HasFocus()` 只是比较 id。

`focus_request` 顺序为 `from_none < from_click < from_top < from_bottom < restore_previous < from_code`（`element.hpp:97`）。`from_code` 最高，代码抢焦点后必须用 `clear_focus_request()` 归零，否则后续点击的 `from_click` 会被门禁永久拒绝。

启用后，Tab 切换焦点由 `view::key()` 兜底处理（`view.cpp:744`）：先让 `shortcut_mgr` 和焦点链（焦点元素 → 父链 → 最上层 layer）处理；只有 Tab `press` 且无人消费时才调 `tab_focus(reverse)`，Shift 反向。这样编辑器的 Tab 缩进（`LineHandler.cpp:335`）不会被抢走。`tab_focus()`（`view.cpp:825`）递归收集所有 layer 中可见、启用、且 `mouse_interact()` 含 `mouse_focus` 但不含 `mouse_no_impact_focus` 的元素，首尾环绕切换并刷新目标区域；工具栏按钮/页签关闭按钮用 `mouse_no_impact_focus` 排除在 Tab 顺序外。

关闭页签/文档时 view 保存的是裸指针，控件销毁不会自动清焦点，必须先 `HandOverFocus()`（`PrettyTextContainer.cpp:552`），目标来自各 App 的 `CollectFocusableViews()`。

---

## 8. 线程模型

- **UI 线程**：`wWinMain` 主线程（`SetThreadName("main_thread")`），跑 `GetMessage`，所有 element / 布局 / 绘制都在这里。
- **TaskManager**（PrettyUtils）：`PostUITask / PostWorkerTask / PostSerialWorkerTask / RegistIdleTask`。worker 一律通过 `PostUITask` 回 UI 线程。
- `PostDiffStackTask` 是「同 key 合并」的任务队列（`view.cpp:44`），关页签、重排这类可能连点的操作都走它（`PrettyTextContainer.cpp:770`）。
- `OnIdle` 由 `TaskManager::RegistIdleTask` 在 `win_active` 时注册、失活时注销（`PrettyTextContainer.cpp:864`），空闲任务里再分发给 `EditorApp_OnIdle` 和 HTTP 请求泵。

---

## 9. 修改 UI 时的实践约定

1. **新增控件**：继承 `element`（或 `h_layout`/`v_layout`/`card_view`），用 `addChild` 挂树，尺寸一律走 FlexBox 的 `width()/height()/flexGrow()/flexShrink()`，不要自己算坐标。
2. **不要直接调 `draw`**：需要重绘就 `ctx.view.refresh(_region)` 或 `view->refresh(ele)`；`draw` 只由父节点递归调用。
3. **改布局后必须重排**：`layout(element, true)` 或 `layout_all(resion)`，只改属性不会触发 `YGNodeCalculateLayout`。
4. **跨线程更新 UI**：一律 `TaskManager::PostUITask`，不要直接碰 element。
5. **新增浮层**：`view->add_layer(nullptr)` 得到第二层，用自己的 canvas 绘制，并处理 `adjust_offset` / `on_dpi_changed`。
6. **布局用 `_region` 的相对坐标**：`element::layout` 回填的 region 已是绝对坐标，但 `context.rc` 是父级传入的裁剪区，两者不要混用。

---

## 10. 关于 elements 源码

`projects/PrettyText/PrettyText.vcxproj` 只加了 `../../include`，**Elements 源码不在本仓库**。本文引用的 fork 源码来自磁盘上的同源工作副本：

```
d:/work/zprettyui/3rdparty/elements/lib/{include,src,host/windows}
```

判断依据：该副本包含 `PrettyTextContainer` 实际调用的全部非上游符号——`layout_resion`、`layout_all`、`PostDiffStackTask`、`set_contrainer`、`add_layer`、`main_layer`、`D2DCanvas`，上游 Cycfi Elements 均无。若确认真实链接的是另一份拷贝，需按 commit 重新核对本文第 2、5、6 节的结论。

---

## 11. 与上游文档的差异清单（避免误读）

- 上游说 `view.content(...)` 装树 —— 本 fork 无 `content`，改用 `add_layer` + `push_layer`。
- 上游说 `canvas` 是 Artist —— 本 fork 是 `D2DCanvas`（Direct2D），API 也不同（`SetColor` / `FillRect` / `ClipRect` / `BeginPaint`）。
- 上游说元素「没有尺寸也没有位置」——本 fork 每个元素都有 `_region`（布局回填）和 `YGNode`（`_node`），尺寸由 `setSize` 写入 Yoga。
- 上游说布局是 limits 嵌套表达式 —— 本 fork 是 `YGNodeCalculateLayout` + `for_each_element` 回填，与 limits 无关。

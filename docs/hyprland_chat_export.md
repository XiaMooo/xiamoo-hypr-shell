# Chat Export (Verbatim)

## 1. user

hyprland能否不用hyprpaper，自己搓一个可交互的背景（gl ? web+ 3d图形引擎？）

## 2. assistant

我先帮你确认一下 Hyprland 现在对“可交互背景”的支持边界，再给你几种能落地的实现路线：真背景层、伪桌面层、以及直接自己写 layer-shell 程序。

## 3. assistant

可以，而且 **不必用 hyprpaper**。  
在 Hyprland 里，最正统的做法不是“改 Hyprland 本体”，而是自己写一个 **Wayland layer-shell 客户端**，把它挂在 **background layer** 或 **bottom layer**。Hyprland 官方文档也明确把 wallpaper 归到 layer 的范畴，不是普通窗口；而 `wlr-layer-shell` 协议本身支持 layer surface 接收指针事件，不想接收时才把 input region 设为空。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Window-Rules/?utm_source=chatgpt.com))

结论先说：

1. **能做静态/动态/3D/网页背景**  
   你完全可以自己写一个程序，用 OpenGL / Vulkan / WebView / Qt Quick / SDL2 / wgpu 渲染，作为背景层常驻。Hyprland 默认那个图本来就只是最底层渲染的默认背景，不是必须依赖 hyprpaper。Hyprland 社区讨论里也提到，可以让其他 layer 接管背景显示。([wiki.hypr.land](https://wiki.hypr.land/0.51.0/Configuring/Keywords/?utm_source=chatgpt.com))

2. **“可交互”分两种：鼠标可交互，键盘可交互**  
   - **鼠标点击/悬停/拖拽：能做。** layer-shell surface 正常可以收 pointer/touch/tablet 事件。([wayland.app](https://wayland.app/protocols/wlr-layer-shell-unstable-v1?utm_source=chatgpt.com))  
   - **键盘交互：可以，但不太适合真正的 background。** layer-shell 默认不收键盘；键盘交互要额外声明，而且 background/bottom 层通常不适合抢焦点。协议和相关文档都说明了 keyboard interactivity 是单独控制的，更多是给 launcher、锁屏、panel 这类层用的。([docs.rs](https://docs.rs/smithay-client-toolkit/latest/smithay_client_toolkit/shell/wlr_layer/enum.KeyboardInteractivity.html?utm_source=chatgpt.com))

所以如果你说的“可交互背景”是：

- 鼠标点一下出粒子、波纹、切换视角  
- 鼠标拖动 3D 场景  
- 桌面边缘 hover 触发效果  
- 点击空白桌面弹点小组件  

这些都能做，而且路线很顺。  
但如果你想要：

- 像 Windows 桌面那样在背景上长期输入文字
- 背景里直接打字控制一个 web app / 游戏
- 同时又不影响正常窗口焦点

这个就会比较拧巴，因为 Wayland/Hyprland 的输入焦点模型不是为“背景桌面应用”优先设计的。([drewdevault.com](https://drewdevault.com/2018/07/29/Wayland-shells.html?utm_source=chatgpt.com))

更实际的实现路线有三条：

### 方案一：自己写一个 layer-shell + OpenGL/wgpu 程序
这是最干净的。

思路是：
- 创建 `zwlr_layer_shell_v1` surface
- 设到 `background` 或 `bottom`
- anchor 四边，全屏铺满输出
- 渲染循环自己跑
- 接收 pointer 事件做交互
- 一般不要抢 keyboard focus

适合：
- shader 背景
- 粒子系统
- 2D/3D 可视化
- 低延迟、低资源占用

技术栈建议：
- **Rust**：`smithay-client-toolkit` / `wayland-rs` + `wgpu`
- **C/C++**：`gtk-layer-shell`、`qt6-wayland`、`wlroots client libs`、`SDL2 + Wayland`
- **Qt/QML**：很好做动画和 UI，但纯 3D 重一点
- **GLFW** 不太适合 layer-shell 本身，除非你自己补协议层

这是我最推荐的路线。

### 方案二：做一个“网页背景”
也能做，但别真把浏览器当 wallpaper 用，最好是：

- 自己写一个 layer-shell 容器
- 里面嵌 `WebKitGTK` 或 Qt WebEngine
- 跑 three.js / babylon.js / 自定义 canvas/webgl

优点：
- 开发快
- UI 和动画很好迭代
- 你熟前端的话很舒服

缺点：
- 占用通常明显高于原生 GL
- 输入/焦点管理更麻烦
- 多显示器同步、帧率和功耗未必理想

如果你只是想要“网页 + 3D 图形引擎”的开发体验，这条是最省事的。

### 方案三：伪背景，不放在 background layer
也就是做一个：
- 无边框
- 固定工作区
- always below / special workspace 风格
- 看起来像桌面背景

这样做交互反而简单，因为它更像普通窗口。  
但缺点也明显：它不是“真正背景”，窗口管理行为会更别扭，切 workspace、多显示器、层级穿透都不如 layer-shell 正。Hyprland 的 layer 规则和普通 window 规则本来就是分开的。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Window-Rules/?utm_source=chatgpt.com))

### 你如果想做“桌面组件式背景”，其实可以这么拆
最实用的是：

- **background layer**：纯渲染，负责 3D/动态背景，不抢键盘
- **top/overlay layer 小组件**：放可点击控件
- 背景只处理鼠标 hover / click 特效
- 真正要输入的东西放成独立 widget / overlay

这比“一个东西既是背景又是完整桌面 shell”更稳。

### 现实中的坑
你动手前最好知道这几个限制：

- **键盘焦点** 是最大坑，尤其你想让背景长期可编辑时。([docs.rs](https://docs.rs/smithay-client-toolkit/latest/smithay_client_toolkit/shell/wlr_layer/enum.KeyboardInteractivity.html?utm_source=chatgpt.com))
- **点击穿透** 需要自己设计：  
  背景要交互就得吃 pointer；一旦吃 pointer，下面自然没有别的东西可以点，因为它已经是最底层了。
- **多显示器** 要按输出分别建 layer surface，不是“一张大画布”就完事。
- **省电**：网页/3D 背景比 hyprpaper 这种静态方案耗电多很多。
- **桌面图标式范式** 在 Wayland/Hyprland 不是主流路径，别按 Windows Explorer 桌面思路硬套。

### 给你的直接建议
如果你是想“自己搓一个真正能玩的可交互背景”，我建议优先级这样排：

**最推荐**：Rust + `smithay-client-toolkit` + `wgpu`  
适合做原生 layer-shell 3D 背景，结构最正。

**次推荐**：Qt6/QML + layer-shell  
适合你更想快速出效果、做动画 UI。

**开发最快**：WebKit/Qt WebEngine + three.js  
适合先验证想法，但资源占用通常不是最优。

如果你的目标是：
- 鼠标交互 3D 背景
- 边角热点
- 桌面状态可视化
- 类似 Rainmeter / 壁纸引擎 但 Wayland 原生

那是完全可做的。  
如果你的目标是：
- “像一个完整桌面壳层”
- 背景上直接选中文本、打字、拖文件、挂各种 web app

那就已经接近自己做 desktop shell 组件了，复杂度会明显上一个台阶。协议设计上也不是最顺手的方向。([github.com](https://github.com/swaywm/wlr-protocols/issues/32?utm_source=chatgpt.com))

你要的话，我下一条可以直接给你一版 **Hyprland 下 layer-shell 背景程序的最小架构图**，或者直接给你一个 **Rust/wgpu 的最小可运行雏形**。

## 4. user

玩个大的，我希望：
1. 背景是可交互的，上面有一只桌宠，workspace桌面有任何窗口全屏的时候，蹦出为一个窗口（通过规则隐藏各种边框等等，并真正悬浮）

## 5. assistant

我先把这件事拆成两部分：一是“真正的可交互背景”，二是“桌宠在全屏时自动脱离背景，变成悬浮窗口”。我去确认一下 Hyprland 现在对 layer-shell、窗口置顶、workspace 跟随、全屏覆盖这几块的现状，再给你一套能落地的架构。

## 6. assistant

已经能确定核心可行性了：  
你的设想不用魔改 Hyprland，本质上是“**一个 layer-shell 背景进程 + 一个桌宠 toplevel 窗口 + 一个监听 Hyprland IPC 的状态机**”。现在我再补一块关键细节：全屏检测和桌宠切换时，Hyprland 能不能稳定配合。

## 7. assistant

可以，而且这次确实能“玩个大的”。  
你这个需求最合理的做法不是把桌宠直接做死在背景层里，而是做成 **双形态桌宠**：

- **形态 A：背景层生物**  
  作为 `layer-shell` 背景的一部分，和可交互桌面背景共用一个渲染进程。背景层本身可以接收鼠标事件；不想接收时再把 input region 设空。([wayland.app](https://wayland.app/protocols/wlr-layer-shell-unstable-v1?utm_source=chatgpt.com))
- **形态 B：真正悬浮窗口**  
  当当前 workspace 出现全屏窗口时，桌宠切换成一个独立的 `xdg_toplevel` 浮动窗口，用 Hyprland 规则去掉边框、圆角、阴影并置顶；必要时再 `pin` 到所有工作区。Hyprland 的 window rules 和 dispatchers 里确实有 `float`、`pin`、`move`、`size`、`center`、`stay_focused`、`alterzorder top` 这些能力。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Window-Rules/))

我直接给你一个可落地架构。

---

## 一、你要的效果，本质上怎么拆

### 1. 可交互背景
自己写一个 Wayland `layer-shell` 客户端，挂到 `background` layer。

它负责：
- 绘制动态背景
- 接收鼠标 hover / click / drag
- 在背景里渲染“桌宠的背景形态”
- 可以做粒子、shader、2D/3D 场景

`wlr-layer-shell` 协议本身就允许 layer surface 正常接收 pointer/touch/tablet 事件。([wayland.app](https://wayland.app/protocols/wlr-layer-shell-unstable-v1?utm_source=chatgpt.com))

### 2. 桌宠脱离为窗口
再单独做一个桌宠窗口进程，或者同一进程里再开一个 `xdg_toplevel`。

它负责：
- 出现在全屏应用之上
- 真正悬浮
- 可拖动、点击、交互
- 不占平铺布局
- 必要时跨 workspace 显示

Hyprland 对浮动、置顶、pin 都是原生支持的。`pin` 只适用于 floating window，这一点官方文档也写了。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Dispatchers/?utm_source=chatgpt.com))

---

## 二、最关键的一点：不要“硬切渲染对象”，要做“同一只宠物，两种壳”

最稳的办法不是把宠物从背景里“抠出来”，而是：

- 后台维护一个统一的 **PetState**
  - 位置
  - 朝向
  - 动画状态
  - 当前表情
  - 是否被点击
  - 物理参数
- 然后有两个前端：
  - `BackgroundPetRenderer`
  - `FloatingPetWindow`

切换时只迁移“显示宿主”，不迁移逻辑状态。

这样桌宠在全屏前后：
- 走路不会断
- 位置能保持连续
- 动画不会重置
- 点击状态可以继承

这比“全屏时销毁背景宠物，再新建窗口宠物”观感好很多。

---

## 三、Hyprland 这边怎么判断“该变身了”

最合适的是监听 **Hyprland IPC socket2**。  
官方 IPC 文档给了事件流，而且明确提到有 fullscreen 相关事件；同时也提醒你 fullscreen 事件不保证严格一进一出，有些窗口会重复请求 fullscreen，所以不能只靠单次事件切换状态。([wiki.hypr.land](https://wiki.hypr.land/IPC/))

所以正确逻辑是：

1. 监听 socket2 的：
   - `openwindow`
   - `closewindow`
   - `movewindow`
   - `changefloatingmode`
   - `pin`
   - `fullscreen` 相关事件
2. **每次收到相关事件后，不直接拍脑袋切换**
3. 而是再跑一次当前状态查询：
   - `hyprctl clients -j`
   - 或查询当前 monitor / workspace 上是否存在 `fullscreen_state_internal != 0` 的窗口

官方文档也说明了 `hyprctl clients` 里的 `fullscreen` 对应 `fullscreen_state_internal`，`fullscreenClient` 对应客户端 fullscreen 状态。window rules 里还能直接按 `match:fullscreen` 和 `match:fullscreen_state_internal/client` 匹配。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Window-Rules/))

也就是说，你的状态机应当是：

- 当前 workspace 无全屏窗口  
  -> 桌宠作为背景层对象显示  
  -> 浮窗桌宠隐藏/销毁
- 当前 workspace 有任意全屏窗口  
  -> 背景层宠物隐藏  
  -> 桌宠浮窗显示并置顶

---

## 四、桌宠浮窗在 Hyprland 里怎么伪装得像“不是窗口”

你要的“通过规则隐藏各种边框等等，并真正悬浮”，这部分 Hyprland 很适合。

你可以让桌宠窗口带固定 class，比如 `DeskPetFloat`，然后配规则：

```ini id="sxxfpa"
windowrule = match:class ^(DeskPetFloat)$, float on
windowrule = match:class ^(DeskPetFloat)$, pin on
windowrule = match:class ^(DeskPetFloat)$, noborder on
windowrule = match:class ^(DeskPetFloat)$, noblur on
windowrule = match:class ^(DeskPetFloat)$, noshadow on
windowrule = match:class ^(DeskPetFloat)$, nofocus on
windowrule = match:class ^(DeskPetFloat)$, no_initial_focus on
windowrule = match:class ^(DeskPetFloat)$, size 220 220
windowrule = match:class ^(DeskPetFloat)$, move 80 80
```

这里思路是：
- `float on`：脱离 tiling
- `pin on`：跨工作区显示，前提是 floating，官方文档写明了这一点。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Window-Rules/))
- `no_initial_focus on`：不要抢焦点。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Window-Rules/))
- 再用装饰类规则把它伪装成“不是窗口”

另外，如果切换后想强制压到最上面，可以再发：

```bash id="7qh46q"
hyprctl dispatch alterzorder top,address:0x....
```

Hyprland 的 dispatcher 里有 `alterzorder`，可把窗口调到 top。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Dispatchers/?utm_source=chatgpt.com))

---

## 五、但有个现实限制：全屏窗口上方显示，不一定该靠“普通窗口”

这里要分两种目标。

### 目标 A：你要的是“真的像桌宠窗口”
那就用 `xdg_toplevel + float + pin + zorder top`。

优点：
- 像正常应用窗口
- 可拖动、可点击、可弹菜单
- 容易做“从背景蹦出来”

风险：
- 个别游戏/独占态 fullscreen 行为可能比较挑
- 某些应用 fullscreen 时对焦点和层级比较敏感
- “总在一切 fullscreen 之上”不如 overlay layer 那么协议级稳定

### 目标 B：你只在乎“全屏时还能看见宠物”
那其实更稳的是：
- 桌宠不是变成普通窗口
- 而是切到 **overlay/top layer layer-shell surface**

也就是“看起来像窗口”，本质还是 layer。  
这样在全屏上方显示，语义更接近面板/OSD/overlay。

所以严格说，**你说的“蹦出为一个窗口”有两种实现**：

1. 真 `xdg_toplevel` 窗口  
2. 伪窗口化的 overlay layer 桌宠

如果你强调：
- 要右键菜单
- 要拖动
- 要未来扩展成小工具窗

那选 1。  
如果你强调：
- 永远在全屏之上最稳
- 不想和窗口管理器打架

那选 2。

---

## 六、我最推荐你的总架构

### 方案：三组件

#### A. `pet-core`
纯逻辑核心：
- 宠物状态机
- 动画系统
- 寻路/行为树
- 位置与碰撞
- 输入事件分发
- 场景状态

#### B. `desktop-bg`
layer-shell 背景客户端：
- 背景特效
- 桌面交互
- 背景态桌宠渲染
- 接收鼠标

#### C. `pet-float`
浮动宠物宿主：
- `xdg_toplevel` 或 overlay layer
- 只负责宠物的“脱离态”显示
- 透明背景
- 可拖动
- 可点击

#### D. `hypr-bridge`
Hyprland 监听桥：
- 订阅 socket2
- 周期/事件触发查询 `hyprctl clients -j`
- 判断当前 monitor/workspace 是否有 fullscreen
- 通知 `pet-core` 切形态

---

## 七、切换逻辑我给你写成状态机

### 状态
- `BackgroundMode`
- `FloatMode`

### 事件
- `WorkspaceChanged`
- `FullscreenAppeared`
- `FullscreenGone`
- `MonitorChanged`
- `PetDragged`
- `UserPinnedPet`

### 规则
- 无 fullscreen：`BackgroundMode`
- 有 fullscreen：`FloatMode`
- 若用户手动把桌宠拖到某个位置，则记录 monitor-local 坐标
- 切回背景时，按同 monitor-local 坐标投影回背景层

### 防抖
Hyprland IPC 文档提醒 fullscreen 事件可能重复触发，所以切换要加：
- 100~200ms debounce
- 再次读取当前 clients 状态确认后再切换 ([wiki.hypr.land](https://wiki.hypr.land/IPC/))

---

## 八、技术栈建议

### 最推荐
**Rust + smithay-client-toolkit + wgpu**

原因：
- Wayland 原生最顺
- layer-shell / xdg-shell 都能认真做
- 状态机和 IPC 也好写
- 性能和稳定性比网页壳更适合长期常驻

### 次推荐
**Qt6 / QML + Qt Wayland**

适合你如果更重视：
- UI 动画快出效果
- 后续加菜单、设置页、小控件

### 不太推荐做主方案
**WebView/three.js**
能跑，但更适合原型验证。常驻桌面背景和宠物这类东西，网页壳的输入、功耗、透明窗口、Wayland 集成都容易变得别扭。

---

## 九、我对你这个想法的判断

这事不是“能不能”，而是“怎么做才不烂”。

**最优解不是单进程单表面硬干到底**，而是：

- 背景：layer-shell
- 桌宠：双宿主
- 状态判断：Hyprland IPC
- 显示切换：状态机
- 不把 Hyprland 当敌人，而是顺着它的 layer/window 语义做

这样做出来的结果会很像：
- 平时宠物在桌面背景上溜达
- 一旦你开全屏视频/游戏/IDE 演示，它“跳出来”悬在画面上
- 退出全屏，它再“落回桌面”

这个体验是能做得很帅的。

你要的话，我下一条直接给你：
**1）完整架构图**，或者  
**2）Rust 版最小 MVP 目录结构 + Hyprland 规则样例 + IPC 监听伪代码**。

## 8. user

我说的不只是full-screen，hyprland平铺管理，大部分默认行为都是直接吃满，此时就要蹦出了，更或者，toggle floating的时候，只要某个区域检测到看不到背景而是一个窗口，就要“蹦出来”了

## 9. assistant

你这个补充很关键：目标已经不是“全屏检测”，而是“**遮挡检测**”。  
也就是桌宠默认属于背景层；只要它所在区域在当前 workspace 里被普通窗口覆盖了，就自动切到悬浮态。这比单纯监听 fullscreen 更对味，我去把 Hyprland 能提供的窗口几何和事件边界确认一下，然后给你一套真正能跑的遮挡方案。

## 10. assistant

对，这就不是“fullscreen 检测”了，而是 **“桌宠遮挡感知”**。  
你真正想要的是：

**桌宠默认住在背景层里；只要它所在的那块区域，在当前 monitor / 当前 workspace 上被普通窗口盖住了，它就自动蹦成悬浮体。**  
这比只盯着 fullscreen 或 floating 更高级，而且更符合 Hyprland 的平铺使用习惯。

这个思路是对的，而且能做。

---

## 你这个需求，正确抽象不是“窗口状态切换”，而是“可见性切换”

建议把桌宠状态改成这三种：

1. **BackgroundEmbedded**  
   它是背景 layer 里的角色，和背景同一套渲染。
2. **FloatingOverlay**  
   它变成前景独立实体，显示在窗口之上。
3. **HiddenTransit**  
   切换瞬间的过渡态，用于做动画，不一定必须。

触发条件不要写成：

- 有 fullscreen -> 蹦出
- toggle floating -> 蹦出

而要写成：

> **如果桌宠当前占据的屏幕区域，被当前可见窗口集合遮挡到超过阈值，就蹦出。**

这才是核心。

---

## Hyprland 能不能支撑这种“遮挡检测”

能，靠两类信息：

### 1）事件流
Hyprland 的 `socket2` 会持续发窗口和工作区相关事件，你可以用它做“该不该重新计算遮挡”的触发器。官方 IPC 文档说明了 `.socket2.sock` 就是实时事件流。([wiki.hypr.land](https://wiki.hypr.land/IPC/))

### 2）窗口几何与状态
Hyprland 的 client 信息里本来就有窗口位置、大小、workspace、floating/fullscreen 这些字段；而 window rules 里也明确区分了 floating、fullscreen、pin、no_initial_focus 等行为。官方规则文档也说明了移动和尺寸坐标是 **monitor-local** 语义，这正好适合你做桌宠区域与窗口矩形的相交判断。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Window-Rules/))

所以实现上就是：

- 监听 socket2
- 每次窗口开关、移动、切 workspace、切 monitor、切 floating/fullscreen 时
- 重新读取当前 clients
- 用窗口矩形去和桌宠的屏幕占位矩形求交
- 遮挡超过阈值就切为浮宠

---

## 最好的判断逻辑：不要看“某个窗口是不是全屏”，要看“桌宠所在矩形有没有被盖住”

你可以给桌宠定义一个逻辑包围盒，比如：

- 桌宠渲染区域：`[x, y, w, h]`
- 或者更细一点，拆成“身体碰撞盒”和“头部碰撞盒”

然后遍历 **当前 monitor 上、当前 workspace 中、当前可见的普通窗口**：

- tiled 窗口
- floating 窗口
- fullscreen 窗口
- pinned 浮窗要单独考虑

对每个窗口求交集面积：

```text
occlusion_ratio = intersection_area(pet_rect, union(all_covering_windows)) / pet_rect_area
```

如果：
- `occlusion_ratio > 0.25`：开始警觉
- `occlusion_ratio > 0.45`：触发蹦出
- `occlusion_ratio < 0.10` 持续 N 帧：落回背景

这样会比“只要碰到窗口就蹦”自然得多，不会抖。

---

## 这比盯 fullscreen / floating 更强，因为 Hyprland 的默认平铺确实经常“视觉上吃满”

你说得对：  
在 Hyprland 里很多时候不是 fullscreen，但视觉结果已经是“桌面背景基本看不到了”。

比如：

- 1 个 tiled 窗口占了整个工作区大部分面积
- 2 个 tiled 窗口左右分栏，桌宠所在角落正好被盖住
- 某个浮动窗口拖过来压住桌宠
- master layout 下主窗口占绝大部分区域

这些场景都不是 fullscreen，但从“桌宠是否还能在背景上生存”来看，本质一样。

所以你不应该基于窗口模式切换，而应该基于 **像素/矩形可见性** 切换。

---

## 你的“某个区域检测到看不到背景而是一个窗口，就蹦出来”——最稳的做法

### 方案 A：几何遮挡检测
这是我最推荐的主方案。

#### 输入：
- 桌宠当前包围盒 `pet_rect`
- 当前 workspace 当前 monitor 上所有可见窗口的矩形

#### 输出：
- 是否切换到浮宠
- 浮宠应该出现在什么位置

#### 优点：
- 不依赖截图
- 不依赖读取屏幕像素
- 快
- 逻辑稳定
- 和 Hyprland 的 IPC/clients 模型天然匹配

---

## 不建议你走“真的去读屏幕像素，检测这里是不是背景色”

这个思路表面酷，实际上很不划算。

因为你想判断的是“被窗口覆盖了没有”，不是“画出来像不像背景”。  
读屏幕像素会遇到：

- 透明窗口
- 模糊/阴影
- 动态背景本身在变
- 多层 compositing
- 截屏路径延迟高
- 对性能和时序不友好

你真正要的是 **拓扑遮挡**，不是视觉识别。  
Hyprland 已经知道哪个窗口在哪个矩形里，所以直接用几何信息就行。

---

## 这套系统应该拆成 4 个模块

### 1. `bg-layer`
真正的背景层，`layer-shell`。
负责：
- 背景动画
- 背景交互
- 背景态桌宠渲染

### 2. `pet-float`
独立桌宠宿主。
可以是：
- `xdg_toplevel` 真窗口  
或
- overlay/top layer 的伪窗口

### 3. `hypr-bridge`
负责跟 Hyprland 说话：
- 监听 `.socket2.sock` 实时事件 ([wiki.hypr.land](https://wiki.hypr.land/IPC/))
- 查询 clients
- 查询当前 active workspace / monitor
- 输出遮挡结果

### 4. `pet-core`
统一桌宠逻辑：
- 动画状态机
- 行为树
- 坐标
- 表情
- 物理
- “是否蹦出”

---

## 关键算法我给你直接定一下

### 桌宠坐标系
桌宠位置统一保存成：

- `monitor_id`
- `anchor_x`, `anchor_y`（monitor-local）
- `pet_w`, `pet_h`

Hyprland 的规则文档明确提到 position 变量和 move/size 都是 monitor-local 语义。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Window-Rules/))

这非常适合：
- 多显示器
- workspace 切换
- 浮宠与背景态位置映射

### 遮挡采样
每次相关事件触发后：

1. 只取当前 monitor、当前 workspace 上可见窗口
2. 去掉你自己的桌宠浮窗
3. 去掉无关 layer 元素
4. 把剩余窗口矩形做 union
5. 与 `pet_rect` 相交
6. 算遮挡比例

### 触发规则
建议不要二值判断，用滞回：

- `遮挡 > 45%` 连续 120ms：蹦出
- `遮挡 < 10%` 连续 500ms：落回
- 中间区间：保持当前态

这样不会因为窗口 resize 或动画抖动疯狂闪烁。

---

## 你提到 toggle floating，也要触发 —— 对，应该作为“重算事件”，不是特殊规则

当窗口：

- open / close
- move / resize
- 切 floating
- 切 fullscreen
- 切 workspace
- monitor 焦点变化

都只是说明：

> “桌宠附近的遮挡拓扑可能变了，重算一次。”

这比专门写：
- `if fullscreen`
- `if floating`

要干净很多。

---

## 关于“蹦出来以后真正悬浮”

这块也建议分两档。

### 档 1：伪窗口 overlay
如果你最在意“永远在最上面，稳定看得见”，那切到 overlay/top layer 更稳。  
因为它不是普通窗口，不容易和 tiling/fullscreen 逻辑纠缠。

### 档 2：真 floating window
如果你最在意“像一个真的桌宠程序窗，可以拖动、右键、菜单、交互”，就切成 `xdg_toplevel` + Hyprland `float` / `pin` / 去装饰。  
Hyprland 规则文档里明确有 `float`、`pin`、`no_initial_focus` 等能力，`pin` 仅适用于 floating window。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Window-Rules/))

我对你的建议是：

- **第一版先用 overlay layer**
- 等逻辑跑顺了，再加“真 floating pet window”模式

因为 overlay 版更稳，更像“从背景里跳出来”。

---

## 还有一个很妙的增强版：不是检测“宠物矩形”，而是检测“宠物脚下出生点”

你可以把判断从“大面积遮挡”再做一层美化：

### 背景态存在条件
只要桌宠的 **出生锚点/脚底点** 还落在可见背景上，它就还能“站在背景里”。

### 浮出条件
如果：
- 脚底点被窗口覆盖  
或者
- 身体矩形遮挡比例超过阈值

就蹦出。

这样视觉上会更合理，因为用户会觉得：
“它本来站在桌面上；桌面被窗口盖住了，它只好跳到前面来。”

---

## 如果你还想更骚一点，可以做“沿窗口边缘逃逸”

不是立刻蹦出来，而是：

1. 先检测桌宠矩形被遮挡
2. 尝试在背景层里沿着窗口边界找一个最近可站立点
3. 找到就跑过去
4. 找不到才浮出

这就会非常像“活的”。

也就是：

- 优先 **避让**
- 其次 **浮出**

这比“被挡就弹出”更像桌宠。

---

## 直接给你一个推荐的行为优先级

### 背景态
- 可见：正常活动
- 轻微遮挡：侧移、逃跑、爬到未遮挡角落
- 重度遮挡：蹦出

### 浮动态
- 默认吸附在窗口边缘、屏幕角落或当前鼠标附近
- 若背景重新露出出生点，则跳回背景
- 若当前 workspace 完全被窗口占满，则继续悬浮

---

## 你这个需求下，Hyprland 的 workspace rule 还能辅助做一些观感优化

比如官方 workspace rules 支持按 workspace 的窗口数量、fullscreen 状态等做匹配，像 `w[...]` 和 `f[...]` 这样的 selector 都是有的。([wiki.hypr.land](https://wiki.hypr.land/Configuring/Workspace-Rules/))

这意味着你还能做额外策略，比如：

- 当某 workspace 只有一个 tiled visible window 时，默认就让桌宠偏向浮出
- 当某 workspace 几乎全空时，桌宠优先背景态
- 当是 special workspace 时，桌宠行为单独设定

不过这些是锦上添花，主逻辑还是遮挡检测。

---

## 最终建议

你的正确路线应该是：

**不是“检测 fullscreen/floating”，而是“检测桌宠所在区域是否还能被视作背景领地”。**

也就是：

- 背景层负责桌面态
- Hyprland IPC 提供窗口事件与几何信息 ([wiki.hypr.land](https://wiki.hypr.land/IPC/))
- 用 monitor-local 矩形求交判断遮挡 ([wiki.hypr.land](https://wiki.hypr.land/Configuring/Window-Rules/))
- 遮挡阈值 + 滞回 + 可选逃逸
- 实在无处可站再切成前景浮宠

这个方案是能做得很顺的，而且比单纯 fullscreen 触发高级很多。

下一步最实在的是我直接给你一版：
**Rust 架构骨架 + 遮挡检测伪代码 + Hyprland IPC 监听流程图。**

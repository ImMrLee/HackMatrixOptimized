# HackMatrix-优化版

<img src="images/header_img.png" width="800">

一个3D桌面环境 (也是一个游戏引擎！！！)

<a href="#">演示视频正在准备哦</a>

## 使用方式

### 在3D环境自由活动（就像在Minecraft）
使用鼠标转动鼠标

<img src="vids/lookAround.gif" width="420">

使用WASD移动 <br>
<img src="images/wasd.webp" width="100">

<img src="vids/move.gif" width="420">

### 打开窗口

HackMatrix 使用 `wofi`.

`d` 原本用于移动, 所以你得按下 `v` 来打开启动器

输入程序名然后按下 `<enter>` 启动应用程序

窗口将会在你面朝的方向启动

按下 `r` 来 [focus](#manually-focus-window) 在窗口上

<img src="vids/openWindow.gif" width="420">

### 手动锁定视角到窗口
看向窗口然后按下 `r`

如果按 `r` 没有反应，先确认准星正对窗口；仍不行时可以用 `Super + 1/2/3...` 直接锁定。


<img src="vids/focus.gif" width="420">

### 退出锁定
视角锁定到特定窗口时按下 `Super+e`

<img src="vids/exitWindow.gif" width="420">

### 关闭窗口
视角锁定到特定窗口然后按下 `Super+q`

### 拖动窗口
在自由视角下按住G可以任意拖动窗口位置，也可以按移动方向键移动窗口位置

### 调整窗口大小
在自由视角下准星对准窗口边缘按住鼠标左键就可以调整窗口大小

### 快捷键

为了便于使用和调试，这个桌面环境有很多特殊快捷键

`Super+<num>` 来定位窗口

<img src="vids/hotkey.gif" width="420">

### 退出 HackMatrix
在自由视角下按下 `<esc>`

退出时会先请求关闭所有窗口，并终止由 HackMatrix 启动的子应用。

### 屏幕截图

按下 `p` 可以把屏幕截图保存到 `<project_dir>/screenshots`
（我还在确定这个project_dir是啥）

### Hackmatrix 菜单
菜单默认隐藏。屏幕左侧边缘有一个竖直长条，中间带箭头。

处于自由视角时，按下 `f` 呼出鼠标（就像二游按下 Alt 呼出鼠标），然后点击左侧长条，菜单会从左侧滑出，约占屏幕宽度五分之一；再次点击长条或点面板右上角 `<<` 收起。

你可以用这个菜单查看/修改/增删模型（HackMatrix 的游戏引擎哲学喵~）、查看日志，或进入 Multiplayer 面板。

`System Config` 页可以调音量/静音、屏幕亮度，以及 FOV、可视距离、鼠标灵敏度、相机速度、窗口动画等 HackMatrix 参数。

`Key Control` 页集中列出主程序的全部键位：可配置项、窗口管理、启动器、聊天/退出、Scene Editor 快捷键、调试键和鼠标操作，并显示当前 `super_modifier`（Super/Alt）。

找到 Scene Editor

Scene Editor 是原来的 Entity Editor 重做版：左侧 `Outliner` 显示场景实体和父子层级，支持搜索、选中、`Ctrl` 多选和拖拽 reparent；右侧 `Inspector` 编辑选中实体的 Transform 和组件；中间保留 3D 视野，点击模型可直接选取并显示选中包围圈。`WASD` 移动相机，按住鼠标中键拖动视角；顶部提供 `Move / Rotate / Scale`（快捷键 `Alt+W / Alt+E / Alt+R`）、`Undo / Redo`、`Resume / Pause`；选中后拖动红/绿/蓝 `X/Y/Z` 轴即可移动、旋转或缩放实体，松手提交到多人世界。新建/删除/组件增删/导入、Inspector 字段编辑也支持 Undo/Redo；`Delete` 删除选中实体、`Ctrl+D` 复制、`Ctrl+C`/`Ctrl+V` 复制粘贴；拖动 gizmo 时按住 `Shift` 可吸附；父节点旋转/缩放会带动后代，多选旋转/缩放围绕共同中心。左下角 `Assets` 会扫描 `vox/`、`assets/`、`models/`，`Add` 导入模型；勾选 `Import as parts` 时按 Assimp 节点拆成多个实体并保留父子层级。模型按路径缓存，同一文件只加载一份 GPU 数据；重新导出模型后可在 Inspector 点 `Reload Model`。材质支持 emissive、glTF alpha mask/alpha blend、double-sided、normal map，以及 metallic/roughness factor 和 glTF metallic-roughness 贴图的简化高光；透明 mesh 按世界空间距离全局排序后绘制，模型 GPU 资源在 Reload/删除后由渲染线程延迟回收。IBL 和骨骼动画仍在后续计划。多人连接时结构编辑会锁定，Inspector 组件编辑变为只读，只允许会同步的 gizmo Transform 编辑；场景快照恢复不会删除后启动的 Wayland/Remote 窗口实体。

`Close` 是取消：会恢复到上次 `Save`（或刚打开编辑器）时的场景状态；只有点击 `Save` 才会把当前改动写入数据库。关闭整个程序时如果编辑器还开着，也会先丢弃未保存的编辑器改动。

`New` 创建的是一个空场景实体：只有相机前方的 `Positionable`，没有模型或灯光，Outliner 里显示为 `Empty Entity`。选中它后在 Inspector 里点 `+ Add Component` 添加 `Model`、`Light` 等组件即可。

Outliner 里的 `[app] kitty (not running)`、`[app] emacs (not running)` 不是当前打开的窗口，而是数据库里保存的 **Bootable 应用定义**（场景里预置的可启动应用）。它们的 `pid` 为空，`boot_on_startup` 为 0 时不会自动启动；鼠标悬停可以看到 command/args/pid。可以用 Outliner 里的 `Apps` 勾选框隐藏这些定义，只看模型/场景实体。

See the [wiki page](https://github.com/collinalexbell/HackMatrix/wiki/Game-Engine) for more info about the game engine and how to use the editor.

这个菜单还有Multyplayer模式，功能大致是可以让其他使用hackmartix的用户可以加入其他人的环境（有点意思，原作者没有说明这个功能，但我发现这个只是能相互看到各自的头像，不能多窗口互联）

### 多人场景不一致

连接时如果双方场景指纹不同，会弹出：

```text
The scene differs, force connect may occur some experience problem. Proceed?
```

选择 `Proceed` 后仍然连接，并且**不会禁用窗口共享**；只是双方场景可能错位或显示异常。选择 `Cancel` 会断开连接。专用服务器会发送 DB-only 指纹，用于检测数据库层面的场景差异。

### 多人聊天

连接多人模式后，按下 `T` 打开右下角聊天栏：

- 输入文字后按 `<enter>` 发送；
- 按 `<esc>` 关闭；
- 玩家加入/离开、窗口控制授权也会以系统消息显示；
- 目前输入只支持 ASCII，中文输入仍受 fcitx5 问题影响。

## 编译 / 安装

完整的依赖安装、发行版命令、wlroots / Crow 配置、构建选项、测试、打包和专用服务器构建，见：

- **[docs/BUILDING.md](docs/BUILDING.md)**

最简流程：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./launch
```

不要用 `sudo` 运行；它需要当前用户的 Wayland / DRM 权限。

---

## 后续计划

| 功能 | 状态 | 说明 |
|------|------|------|
| 多人游戏 | 正在测试 | 连接性已支持，窗口共享控制功能在测试中 |
| 专用服务器 | 正在测试 | 正常运行，可以被连接，稳定性问题仍需测试 |
| 更好的交互 | 正在测试 | 增加准星操作，灵感来源于Minecraft的WaylandCraft MOD |
| 场景自定义便捷化 | 待办项 | 目的实现场景自由，让用户有一个属于自己的空间 |

**祝您体验愉快！**

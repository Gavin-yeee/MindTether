# MindTether

> See how you study, not just how much you watched.  
> 看见学习的过程，而不只是视频的进度。

MindTether 是一款面向 Edge 网课学习者的本地 Windows 学习监督工具。它把 **Windows Core Audio** 与 **Edge 浏览器扩展** 结合起来，识别视频的播放、暂停、快进、回退等行为，通过状态机判断 **Study / Think / Rest / Quiz** 四种学习状态，并在状态切换时自动写入本地日志。程序还提供实时状态显示、休息倒计时与提醒、学习数据查看等功能。

所有学习数据都保存在本机，无需注册账号，也不依赖云端服务。

**Current release: v1.2.0** · Windows x64 · C++17 / Win32 API / Edge Extension (Manifest V3)

## ✨ 功能特性

- **双源行为采集**：Windows Core Audio 读取 Edge 的音频会话；Edge 扩展监听 `<video>` 的播放、暂停、快进、回退、结束等事件
- **四状态自动判定**：Study（学习）、Think（思考）、Rest（休息）、Quiz（刷题）
- **暂停防抖**：暂停不超过 3 秒视为误触，不单独记录
- **学习日志**：状态切换时自动写入 `study_log.csv`，记录起止时间、持续秒数、快进/回退次数等 15 个字段
- **休息提醒**：提供休息倒计时、超时提醒，以及“继续学习”“再休息 5 分钟”等操作
- **数据查看**：查看已记录的学习状态和时段统计
- **刷题记录**：通过刷题按钮进入 Quiz 状态并记录刷题信息
- **本地运行**：数据保存在本机；程序为单可执行文件，静态链接，无外部运行时依赖
- **设置保存**：休息时长、提醒次数等设置自动写入 `MindTether_settings.txt`

## 🧠 状态判定逻辑

| 状态 | 触发条件 |
|---|---|
| **Study** | Edge 视频正在播放 |
| **Think** | 暂停超过 3 秒，且不超过 270 秒 |
| **Rest** | 暂停超过 270 秒 |
| **Quiz** | 点击刷题按钮期间 |

> 暂停不超过 3 秒按误触处理，不单独记录。  
> 3 秒、270 秒等阈值是当前版本的经验设定，不是自适应或最优参数。

## 🏗️ 系统结构

```text
Edge 视频页面
  ├─ content.js  : 监听 play / pause / seek / ended 等视频事件，每 5 秒发送心跳
  └─ background.js: 只转发当前活动标签页的消息
          │
          │  本机 HTTP（127.0.0.1:36789）
          ▼
    MindTether.exe
       ├─ Windows Core Audio：监测 Edge 音频会话（播放状态检测 / 兜底）
       ├─ 状态机：Study / Think / Rest / Quiz
       ├─ study_log.csv：状态切换时写入学习日志
       └─ 界面：当前状态、休息提醒、数据查看、设置

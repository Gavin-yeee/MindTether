/**
 * MindTether Video Monitor - Content Script
 * 监控页面中所有 <video> 元素的播放状态，并将事件发送到 background script。
 *
 * 事件流说明:
 * - 播放:   play → "play"
 * - 暂停:   pause → "pause"
 * - 快进/退: seeking → "pause" + "seek"(带方向), seeked → "play"（若仍在播放）
 * - 结束:   ended → "pause"
 * - 静音切换: volumechange → 带 isMuted 字段的 play/pause
 *
 * seeking 期间浏览器会先触发 pause 再触发 seeking，这里通过 isSeeking 标志
 * 抑制 seeking 引发的多余 pause，统一由 seeking/seeked 处理快进快退。
 */

(function () {
  // ---- 状态 ---------------------------------------------------------------
  const ACTIVE_TIMEOUT = 500;
  let activeVideo = null;
  let watchedVideos = new WeakSet();
  let debounceTimer = null;
  // 用 WeakMap 记录每个视频是否正在 seeking（避免 pause/play 重复上报）
  let seekingMap = new WeakMap();
  // 心跳定时器
  let heartbeatInterval = null;
  // 记录视频上一次的 currentTime，用于判断快进/回退方向
  let lastVideoTime = null;

  // ---- 工具函数 ------------------------------------------------------------

  const TAG = "[MindTether]";

  function send(msg) {
    try {
      chrome.runtime.sendMessage(msg);
    } catch (_) {
      console.warn(TAG, "sendMessage 失败，扩展上下文可能已失效", _);
    }
  }

  function getVideoUrl(video) {
    if (video.currentSrc) return video.currentSrc;
    if (video.src && video.src !== "") return video.src;
    const source = video.querySelector("source[src]");
    if (source) return source.src;
    return null;
  }

  function buildMessage(type, video) {
    return {
      type: type,
      timestamp: Date.now(),
      videoUrl: getVideoUrl(video) || undefined,
      isMuted: video.muted
    };
  }

  // ---- 心跳机制 ------------------------------------------------------------

  /** 启动心跳：每 5 秒上报一次当前播放中视频的状态 */
  function startHeartbeat() {
    if (heartbeatInterval !== null) {
      clearInterval(heartbeatInterval);
    }
    heartbeatInterval = setInterval(() => {
      const videos = document.querySelectorAll("video");
      for (const video of videos) {
        if (!video.paused && !video.ended) {
          send({
            type: "play",
            timestamp: Date.now(),
            videoUrl: video.currentSrc || "",
            isMuted: video.muted
          });
          break;
        }
      }
    }, 5000);
  }

  /** 停止心跳 */
  function stopHeartbeat() {
    if (heartbeatInterval !== null) {
      clearInterval(heartbeatInterval);
      heartbeatInterval = null;
    }
  }

  // ---- 事件处理器 ----------------------------------------------------------

  function onPlay(e) {
    const video = e.target;
    if (seekingMap.get(video)) {
      console.log(TAG, "onPlay 被 seekingMap 抑制，跳过");
      return;
    }
    setActiveVideo(video);
    send(buildMessage("play", video));
    lastVideoTime = video.currentTime;
    console.log(TAG, "play → lastVideoTime =", lastVideoTime.toFixed(2));
    startHeartbeat();
  }

  // 播放过程中持续记录播放位置，供 seeking 时判断快进/回退方向。
  // 原来 lastVideoTime 只在 play/seeking/seeked 时更新，长时间播放后回退会被误判为快进；
  // 页面刷新后视频已在播放时也没有 onPlay，first seeking 会因 lastVideoTime 为 null 被跳过。
  function onTimeUpdate(e) {
    lastVideoTime = e.target.currentTime;
  }

  function onPause(e) {
    const video = e.target;
    if (seekingMap.get(video)) {
      console.log(TAG, "onPause 被 seekingMap 抑制，跳过");
      return;
    }
    send(buildMessage("pause", video));
    console.log(TAG, "pause → currentTime =", video.currentTime.toFixed(2));
    stopHeartbeat();
  }

  function onSeeking(e) {
    const video = e.target;
    const t0 = performance.now();
    seekingMap.set(video, true);
    setActiveVideo(video);
    send(buildMessage("pause", video));
    stopHeartbeat();

    const prev = lastVideoTime;
    const curr = video.currentTime;
    if (prev !== null) {
      const direction = curr > prev ? "forward" : "backward";
      const seconds = Math.abs(curr - prev);
      console.log(
        TAG,
        "seeking @" + t0.toFixed(1) + "ms",
        "| prev =", prev.toFixed(3),
        ", curr =", curr.toFixed(3),
        ", dir =", direction,
        ", sec =", seconds.toFixed(3)
      );
      send({
        type: "seek",
        direction: direction,
        seconds: seconds,
        timestamp: Date.now()
      });
    } else {
      console.log(TAG, "seeking @" + t0.toFixed(1) + "ms",
                  "| SKIPPED: lastVideoTime is null");
    }
    lastVideoTime = curr;
  }

  function onSeeked(e) {
    const video = e.target;
    const t0 = performance.now();
    seekingMap.set(video, false);
    lastVideoTime = video.currentTime;
    console.log(TAG, "seeked  @" + t0.toFixed(1) + "ms",
                "| lastVideoTime =", lastVideoTime.toFixed(3),
                ", paused =", video.paused);
    if (!video.paused) {
      send(buildMessage("play", video));
      startHeartbeat();
    }
  }

  function onEnded(e) {
    const video = e.target;
    send(buildMessage("pause", video));
    console.log(TAG, "ended");
    stopHeartbeat();
  }

  function onVolumeChange(e) {
    const video = e.target;
    send({
      type: video.paused ? "pause" : "play",
      timestamp: Date.now(),
      videoUrl: getVideoUrl(video) || undefined,
      isMuted: video.muted
    });
  }

  // ---- 活跃视频管理 --------------------------------------------------------

  function setActiveVideo(video) {
    if (activeVideo === video) return;

    clearTimeout(debounceTimer);
    debounceTimer = setTimeout(() => {
      activeVideo = video;
    }, ACTIVE_TIMEOUT);
  }

  function bindEvents(video) {
    if (watchedVideos.has(video)) return;
    watchedVideos.add(video);

    video.addEventListener("play", onPlay);
    video.addEventListener("pause", onPause);
    video.addEventListener("seeking", onSeeking);
    video.addEventListener("seeked", onSeeked);
    video.addEventListener("timeupdate", onTimeUpdate);
    video.addEventListener("ended", onEnded);
    video.addEventListener("volumechange", onVolumeChange);
    console.log(TAG, "已绑定事件到 <video>:", getVideoUrl(video) || video.src || "(无src)");
  }

  function unbindEvents(video) {
    video.removeEventListener("play", onPlay);
    video.removeEventListener("pause", onPause);
    video.removeEventListener("seeking", onSeeking);
    video.removeEventListener("seeked", onSeeked);
    video.removeEventListener("timeupdate", onTimeUpdate);
    video.removeEventListener("ended", onEnded);
    video.removeEventListener("volumechange", onVolumeChange);
  }

  // ---- 页面卸载处理 --------------------------------------------------------

  function notifyPauseAndCleanup() {
    if (activeVideo && !activeVideo.paused) {
      send(buildMessage("pause", activeVideo));
    }
    stopHeartbeat();
    document.querySelectorAll("video").forEach(unbindEvents);
  }

  window.addEventListener("pagehide", notifyPauseAndCleanup);
  window.addEventListener("beforeunload", notifyPauseAndCleanup);

  // ---- MutationObserver：动态检测新增 <video> 元素 -------------------------

  const observer = new MutationObserver((mutations) => {
    for (const mutation of mutations) {
      for (const node of mutation.addedNodes) {
        if (node.nodeName === "VIDEO") {
          bindEvents(node);
          if (!node.paused) {
            lastVideoTime = node.currentTime;
            setActiveVideo(node);
            send(buildMessage("play", node));
          }
        } else if (node.querySelectorAll) {
          node.querySelectorAll("video").forEach(bindEvents);
        }
      }
    }
  });

  // ---- 初始化 --------------------------------------------------------------

  function init() {
    console.log(TAG, "content script 初始化");
    const videos = document.querySelectorAll("video");
    console.log(TAG, "发现", videos.length, "个 <video> 元素");
    videos.forEach(bindEvents);
    for (const v of videos) {
      if (!v.paused && !v.ended) { lastVideoTime = v.currentTime; break; }
    }

    observer.observe(document.documentElement, {
      childList: true,
      subtree: true
    });
  }

  // ---- 状态巡检（心跳兜底）-------------------------------------------------
  // 目的：不依赖 play/pause 事件，每 5 秒主动核对一次视频的真实播放状态。
  // 若某段时间内事件缺失（例如脚本注入时视频已在播放、播放器切换分段、
  // 静音但未触发 pause 等），桌面程序会因收不到信号而退回音频检测，
  // 从而把"无声"误判为"暂停"。此巡检可保证信号持续送达。
  let patrolCount = 0;
  setInterval(function () {
    try {
      patrolCount++;
      const videos = document.querySelectorAll("video");
      if (videos.length === 0) {
        // 当前活动标签页没有 video 时也要持续上报 pause，
        // 否则主程序 10 秒收不到扩展消息会回退到音频检测。
        console.log(TAG, "[巡检#" + patrolCount + "] 页面上没有 <video> 元素，上报 pause");
        send({
          type: "pause",
          timestamp: Date.now(),
          isMuted: false
        });
        return;
      }

      let playingVideo = null;
      for (const v of videos) {
        if (!v.paused && !v.ended) { playingVideo = v; break; }
      }

      if (playingVideo) {
        console.log(TAG, "[巡检#" + patrolCount + "] 在播放 → 上报 play",
                    "currentTime =", playingVideo.currentTime.toFixed(2),
                    "muted =", playingVideo.muted);
        send({
          type: "play",
          timestamp: Date.now(),
          videoUrl: playingVideo.currentSrc || playingVideo.src || undefined,
          isMuted: playingVideo.muted
        });
      } else {
        console.log(TAG, "[巡检#" + patrolCount + "] 未在播放 → 上报 pause（共",
                    videos.length, "个 video）");
        send({
          type: "pause",
          timestamp: Date.now(),
          isMuted: videos[0].muted
        });
      }
    } catch (err) {
      console.warn(TAG, "状态巡检异常:", err);
    }
  }, 5000);

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();

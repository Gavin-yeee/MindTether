// MindTether - HTTP 版背景脚本
const SERVER = 'http://127.0.0.1:36789';

function sendToServer(message) {
  fetch(SERVER, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(message),
    keepalive: true
  }).catch(err => console.log('[MindTether] 发送失败:', err));
}

// 只转发“当前聚焦窗口的活动标签页”发来的消息；
// 其他标签页的 5 秒巡检 / 心跳一律丢弃，避免多个标签页的 play / pause 互相干扰。
async function isFocusedTab(tabId) {
  try {
    const tabs = await chrome.tabs.query({ active: true, lastFocusedWindow: true });
    return tabs.length > 0 && tabs[0].id === tabId;
  } catch (err) {
    console.warn('[MindTether] 查询当前活动标签页失败:', err);
    return false;
  }
}

chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
  if (sender.tab) {                       // 来自标签页的消息：校验是否为当前活动标签页
    isFocusedTab(sender.tab.id).then(ok => {
      if (ok) sendToServer(msg);
      sendResponse({ ok: true, skipped: !ok });
    });
    return true;                          // 异步调用 sendResponse
  }
  sendToServer(msg);                      // 非标签页来源：保持原行为
  sendResponse({ ok: true });
});

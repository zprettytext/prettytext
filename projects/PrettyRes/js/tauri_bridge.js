/**
 * Standalone Tauri Core Bridge
 * 提取自 Tauri 自动注入脚本，保留了最核心的通讯能力，适用于非标准的 Tauri 环境 (例如其它原生的 Webview 自行实现)。
 */
(function () {
  if (window.__TAURI_INTERNALS__) return; // 避免重复注入

  // 1. 初始化基础环境变量
  Object.defineProperty(window, 'isTauri', { value: true });

  const internals = { plugins: {} };
  Object.defineProperty(window, '__TAURI_INTERNALS__', { value: internals });

  // 2. JSBridge 基础通道
  // 这里兜底注入 window.ipc。如果是 WebView2，它通常自带 window.chrome.webview
  // 如果是其他环境，你可以根据实际情况替换这里的 postMessage 发送逻辑
  if (!window.ipc) {
    Object.defineProperty(window, 'ipc', {
      value: Object.freeze({
        postMessage: (s) => {
          if (window.chrome && window.chrome.webview) {
            window.chrome.webview.postMessage(s);
          } else {
            console.warn('Fallback IPC bridge. Sent message:', s);
          }
        }
      })
    });
  }

  // 与原生约定好的防篡改/校验 Key，必须与 Native 侧保持一致
  const __TAURI_INVOKE_KEY__ = JSON.parse('"?CI3+*1oXxByGZ7Pp@u)"');

  // 处理参数序列化 (兼容 ArrayBuffer等二进制通过 JSON 字符串化时丢失的问题)
  function processIpcMessage(message) {
    if (message instanceof ArrayBuffer || ArrayBuffer.isView(message) || Array.isArray(message)) {
      return { contentType: 'application/octet-stream', data: message };
    } else {
      const data = JSON.stringify(message, (_k, val) => {
        const SERIALIZE_TO_IPC_FN = '__TAURI_TO_IPC_KEY__';
        if (val instanceof Map) return Object.fromEntries(val.entries());
        else if (val instanceof Uint8Array) return Array.from(val);
        else if (val instanceof ArrayBuffer) return Array.from(new Uint8Array(val));
        else if (typeof val === 'object' && val !== null && SERIALIZE_TO_IPC_FN in val) return val[SERIALIZE_TO_IPC_FN]();
        else return val;
      });
      return { contentType: 'application/json', data };
    }
  }

  // 将消息通过 JSBridge 发送到 Native 端
  internals.postMessage = function sendIpcMessage(message) {
    const { cmd, callback, error, payload, options } = message;
    
    const { data } = processIpcMessage({
      cmd,
      callback,
      error,
      options,
      payload,
      __TAURI_INVOKE_KEY__
    });
    
    window.ipc.postMessage(data);
  };

  internals.ipc = Object.freeze((message) => internals.postMessage(message));

  // --- 回调函数管理映射表 ---
  const callbacks = new Map();

  function uid() {
    return window.crypto.getRandomValues(new Uint32Array(1))[0];
  }

  function registerCallback(callback, once) {
    const identifier = uid();
    callbacks.set(identifier, (data) => {
      if (once) unregisterCallback(identifier);
      return callback && callback(data);
    });
    return identifier;
  }

  function unregisterCallback(id) {
    callbacks.delete(id);
  }

  // （被 Native 调用）由 Native 端执行该 JS 方法，将结果抛回给 JS 的 Promise
  function runCallback(id, data) {
    const callback = callbacks.get(id);
    if (callback) {
      callback(data);
    } else {
      console.warn(`[TAURI] Couldn't find callback id ${id}.`);
    }
  }

  internals.transformCallback = registerCallback;
  internals.unregisterCallback = unregisterCallback;
  internals.runCallback = runCallback;

  // 3. 支持 Invoke 调用，封装为 Promise
  internals.invoke = function (cmd, payload = {}, options) {
    return new Promise(function (resolve, reject) {
      const callback = registerCallback((r) => {
        resolve(r);
        unregisterCallback(error); // 成功时释放异常 callback
      }, true);
      const error = registerCallback((e) => {
        reject(e);
        unregisterCallback(callback); // 异常时释放成功 callback
      }, true);

      internals.ipc({ cmd, callback, error, payload, options });
    });
  };

  // 4. 支持从 Native 端向 Webview 广播 / 触发事件通知
  // 当 Native 端发事件时，执行类似: window.__internal_unstable_listeners_function_id__(eventData, [id])
  Object.defineProperty(window, '__internal_unstable_listeners_function_id__', {
    value: function (eventData, ids) {
      const listeners = (window['__internal_unstable_listeners_object_id__'] && window['__internal_unstable_listeners_object_id__'][eventData.event]) || [];
      for (const id of ids) {
        const listener = listeners[id];
        if (listener) {
          eventData.id = id;
          internals.runCallback(listener.handlerId, eventData);
        }
      }
    }
  });

  // （解绑监听器）会被前端包库 (@tauri-apps/api/event) 依赖调用来取消事件监听
  Object.defineProperty(window, '__TAURI_EVENT_PLUGIN_INTERNALS__', {
    value: {
      unregisterListener: (event, eventId) => {
        const listeners = (window['__internal_unstable_listeners_object_id__'] || {})[event];
        if (listeners && listeners[eventId]) {
          internals.unregisterCallback(listeners[eventId].handlerId);
        }
      }
    }
  });

})();

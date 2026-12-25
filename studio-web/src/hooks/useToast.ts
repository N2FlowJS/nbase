import { useCallback, useEffect, useRef, useState } from "react";

export type ToastState = { msg: string; kind: "ok" | "err" } | null;

export function useToast(initialStatus = "Ready.") {
  const [statusMsg, setStatusMsg] = useState(initialStatus);
  const [toast, setToast] = useState<ToastState>(null);
  const [copiedKey, setCopiedKey] = useState("");
  const toastTimerRef = useRef<number | null>(null);
  const copyTimerRef = useRef<number | null>(null);

  useEffect(() => {
    return () => {
      if (toastTimerRef.current !== null) window.clearTimeout(toastTimerRef.current);
      if (copyTimerRef.current !== null) window.clearTimeout(copyTimerRef.current);
    };
  }, []);

  const showToast = useCallback((msg: string, kind: "ok" | "err" = "ok") => {
    setStatusMsg(msg);
    setToast({ msg, kind });
    if (toastTimerRef.current !== null) window.clearTimeout(toastTimerRef.current);
    toastTimerRef.current = window.setTimeout(() => {
      setToast((cur) => (cur?.msg === msg ? null : cur));
      toastTimerRef.current = null;
    }, 3200);
  }, []);

  const copyText = useCallback(
    async (key: string, text: string) => {
      try {
        await navigator.clipboard.writeText(text);
        setCopiedKey(key);
        setStatusMsg("Copied to clipboard.");
        if (copyTimerRef.current !== null) window.clearTimeout(copyTimerRef.current);
        copyTimerRef.current = window.setTimeout(() => {
          setCopiedKey((c) => (c === key ? "" : c));
          copyTimerRef.current = null;
        }, 1500);
      } catch {
        showToast("Clipboard permission denied", "err");
      }
    },
    [showToast]
  );

  return {
    statusMsg,
    setStatusMsg,
    toast,
    copiedKey,
    showToast,
    copyText,
  };
}

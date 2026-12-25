import React from "react";

export function Toast({
  toast,
}: {
  toast: { msg: string; kind: "ok" | "err" } | null;
}) {
  if (!toast) return null;
  return (
    <div
      className={`fixed bottom-10 right-5 z-50 rounded px-4 py-2 text-xs font-semibold text-white shadow-lg ${
        toast.kind === "err" ? "bg-rose-600" : "bg-[#0b3c78]"
      }`}
    >
      {toast.msg}
    </div>
  );
}

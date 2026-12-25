import React from "react";

export interface TabItem<T extends string> {
  id: T;
  label: string;
  icon: React.ReactNode;
}

export function TabBar<T extends string>({
  items,
  active,
  onSelect,
}: {
  items: Array<TabItem<T>>;
  active: T;
  onSelect: (id: T) => void;
}) {
  return (
    <nav className="border-b border-slate-200 bg-slate-50 dark:border-slate-800 dark:bg-slate-900">
      <div className="mx-auto flex max-w-6xl gap-1.5 overflow-x-auto px-5 py-2.5">
        {items.map((item) => {
          const isActive = active === item.id;
          return (
            <button
              key={item.id}
              onClick={() => onSelect(item.id)}
              className={`inline-flex shrink-0 items-center gap-1.5 rounded border px-4 py-1.5 text-xs font-semibold transition ${
                isActive
                  ? "border-[#0b3c78] bg-[#0b3c78] text-white shadow-sm"
                  : "border-slate-300 bg-white text-slate-700 hover:border-slate-400 hover:bg-slate-100"
              }`}
            >
              {item.icon}
              {item.label}
            </button>
          );
        })}
      </div>
    </nav>
  );
}

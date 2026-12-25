import { Check, Copy } from "lucide-react";
import { VectorRecord } from "../lib/api";
import { Button, Modal, tryParseNestedJson } from "./ui";

interface VectorInspectModalProps {
  vector: VectorRecord;
  copiedKey: string;
  onClose: () => void;
  onCopy: (key: string, text: string) => void;
  onFindSimilar: (id: string) => void;
  onEdit: (v: VectorRecord) => void;
}

export function VectorInspectModal({
  vector,
  copiedKey,
  onClose,
  onCopy,
  onFindSimilar,
  onEdit,
}: VectorInspectModalProps) {
  return (
    <Modal
      title={`Vector #${String(vector.id)}`}
      onClose={onClose}
      actions={
        <>
          <Button size="xs" onClick={() => onCopy("modal-vec", JSON.stringify(vector, null, 2))}>
            {copiedKey === "modal-vec" ? (
              <Check className="h-3 w-3 text-emerald-600" />
            ) : (
              <Copy className="h-3 w-3" />
            )}
            Copy JSON
          </Button>
          <Button
            variant="subtle"
            size="xs"
            onClick={() => onFindSimilar(String(vector.id))}
          >
            Find Similar
          </Button>
          <Button
            variant="primary"
            size="xs"
            onClick={() => onEdit(vector)}
          >
            Edit
          </Button>
        </>
      }
    >
      <pre className="max-h-[65vh] overflow-auto bg-slate-900 p-4 font-mono text-xs text-slate-100">
        {JSON.stringify(
          vector.metadata
            ? {
                ...vector,
                metadata: Object.fromEntries(
                  Object.entries(vector.metadata).map(([k, v]) => [
                    k,
                    tryParseNestedJson(v) ?? v,
                  ])
                ),
              }
            : vector,
          null,
          2
        )}
      </pre>
    </Modal>
  );
}

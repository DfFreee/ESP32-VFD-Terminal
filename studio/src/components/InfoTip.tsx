import { useState } from 'react';
import {
  FloatingPortal,
  autoUpdate,
  flip,
  offset,
  shift,
  useDismiss,
  useFloating,
  useFocus,
  useHover,
  useInteractions,
  useRole,
} from '@floating-ui/react';
import { Info } from 'lucide-react';

interface InfoTipProps {
  title?: string;
  text: string;
  className?: string;
}

/**
 * Reusable smart tooltip backed by @floating-ui/react.
 * Automatically flips and shifts within viewport bounds to prevent clipping.
 */
export function InfoTip({ title, text, className = '' }: InfoTipProps) {
  const [open, setOpen] = useState(false);

  const { refs, floatingStyles, context } = useFloating({
    open,
    onOpenChange: setOpen,
    placement: 'top',
    whileElementsMounted: autoUpdate,
    middleware: [offset(8), flip({ padding: 8 }), shift({ padding: 8 })],
  });

  const hover = useHover(context, { move: false, delay: { open: 100, close: 80 } });
  const focus = useFocus(context);
  const dismiss = useDismiss(context);
  const role = useRole(context, { role: 'tooltip' });
  const { getReferenceProps, getFloatingProps } = useInteractions([
    hover,
    focus,
    dismiss,
    role,
  ]);

  return (
    <>
      <button
        type="button"
        ref={refs.setReference}
        aria-label={title || '参数说明'}
        className={`inline-flex h-4 w-4 items-center justify-center rounded-full text-[var(--text-muted)] transition hover:bg-[var(--accent-soft)] hover:text-[var(--accent)] focus:outline-none ${className}`}
        {...getReferenceProps()}
      >
        <Info className="h-3.5 w-3.5" />
      </button>
      {open && (
        <FloatingPortal>
          <div
            ref={refs.setFloating}
            style={floatingStyles}
            className="z-[100] max-w-[260px] rounded-lg border border-[var(--border-strong)] bg-[var(--surface)] px-3 py-2 text-xs leading-relaxed text-[var(--text)] shadow-xl"
            {...getFloatingProps()}
          >
            {title && (
              <div className="mb-1 font-semibold text-[var(--accent)]">{title}</div>
            )}
            <div className="text-[var(--text-muted)]">{text}</div>
          </div>
        </FloatingPortal>
      )}
    </>
  );
}

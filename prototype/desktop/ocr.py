# /// script
# requires-python = ">=3.11"
# dependencies = ["rapidocr==3.10.1", "onnxruntime==1.32.0"]
# ///
"""Run `uv run ocr.py IMAGE` on a line crop, or add --page for text detection."""
import argparse
import base64
import json
import sys
from contextlib import redirect_stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", help="Image file (defaults to PNG on stdin)")
    parser.add_argument("--page", action="store_true", help="Detect lines in a larger image")
    parser.add_argument("--stream", action="store_true", help="Read batches of line crops as JSONL")
    args = parser.parse_args()
    with redirect_stdout(sys.stderr):
        from rapidocr import RapidOCR

        engine = RapidOCR(params={
            "EngineConfig.onnxruntime.intra_op_num_threads": 2,
            "EngineConfig.onnxruntime.inter_op_num_threads": 1,
        })
    def recognize(source):
        with redirect_stdout(sys.stderr):
            result = engine(source, use_det=args.page, use_cls=args.page)
        return [{"text": text, "score": float(score)}
                for text, score in zip(result.txts or (), result.scores or ())]

    if args.stream:
        for frame in sys.stdin.buffer:
            rows = []
            for encoded in json.loads(frame):
                lines = recognize(base64.b64decode(encoded))
                rows.append(lines[0] if lines else {"text": "", "score": None})
            print(json.dumps(rows), flush=True)
    else:
        print(json.dumps(recognize(args.image or sys.stdin.buffer.read())))


if __name__ == "__main__":
    main()

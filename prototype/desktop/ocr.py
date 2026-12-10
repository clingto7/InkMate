# /// script
# requires-python = ">=3.11"
# dependencies = ["rapidocr==3.10.1", "onnxruntime==1.32.0"]
# ///
"""Run `uv run ocr.py IMAGE` on a line crop, or add --page for text detection."""
import argparse
import json
import sys
from contextlib import redirect_stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", help="Image file (defaults to PNG on stdin)")
    parser.add_argument("--page", action="store_true", help="Detect lines in a larger image")
    args = parser.parse_args()
    source = args.image or sys.stdin.buffer.read()
    with redirect_stdout(sys.stderr):
        from rapidocr import RapidOCR

        engine = RapidOCR(params={
            "EngineConfig.onnxruntime.intra_op_num_threads": 2,
            "EngineConfig.onnxruntime.inter_op_num_threads": 1,
        })
        result = engine(source, use_det=args.page, use_cls=args.page)
    lines = [{"text": text, "score": float(score)}
             for text, score in zip(result.txts or (), result.scores or ())]
    print(json.dumps(lines, ensure_ascii=True))


if __name__ == "__main__":
    main()

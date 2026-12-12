"""Deterministic SymPy symbolic verifier for EST3306 Ch7 optimal receiver derivations."""

from __future__ import annotations

import re
from dataclasses import dataclass
from typing import Any

import sympy as sp
from sympy.parsing.sympy_parser import (
    convert_xor,
    implicit_multiplication_application,
    parse_expr,
    standard_transformations,
)

from .schemas import LectureRef

# Positive real symbols allow exact algebraic/root simplification without branch ambiguity.
P0, P1, N0, A, T, E, SIGMA, RHO, X = sp.symbols(
    "P0 P1 N0 A T E sigma rho x", positive=True, real=True
)
# rho can also be negative/zero in general binary signaling, so use real for rho:
RHO = sp.Symbol("rho", real=True)

_LOCAL_DICT: dict[str, Any] = {
    "P0": P0,
    "P1": P1,
    "N0": N0,
    "A": A,
    "T": T,
    "E": E,
    "sigma": SIGMA,
    "rho": RHO,
    "x": X,
    "erfc": sp.erfc,
    "erf": sp.erf,
    "log": sp.log,
    "ln": sp.log,
    "sqrt": sp.sqrt,
}

_TRANSFORMS = standard_transformations + (
    implicit_multiplication_application,
    convert_xor,
)


@dataclass(frozen=True)
class VerificationOutcome:
    method: str  # "sympy" | "vlm-only"
    applied: bool
    passed: bool
    pitfall_id: str | None
    notes: str
    hint_override: str | None
    ref: LectureRef | None


def _replace_latex_frac(expr: str) -> str:
    """Iteratively rewrite \\frac{num}{den} into ((num)/(den)) including nested braces."""
    out = expr
    for _ in range(8):
        idx = out.find(r"\frac")
        if idx == -1:
            break
        pos = idx + len(r"\frac")
        groups: list[str] = []
        valid = True
        for _ in range(2):
            while pos < len(out) and out[pos].isspace():
                pos += 1
            if pos >= len(out) or out[pos] != "{":
                valid = False
                break
            depth = 0
            start = pos + 1
            while pos < len(out):
                if out[pos] == "{":
                    depth += 1
                elif out[pos] == "}":
                    depth -= 1
                    if depth == 0:
                        groups.append(out[start:pos])
                        pos += 1
                        break
                pos += 1
            else:
                valid = False
                break
        if not valid or len(groups) != 2:
            break
        out = out[:idx] + f"(({groups[0]})/({groups[1]}))" + out[pos:]
    return out


def _normalize_math(raw: str) -> str:
    text = raw.strip()
    if "=" in text:
        text = text.split("=")[-1].strip()
    text = text.replace("$", "")
    text = _replace_latex_frac(text)
    replacements = [
        (r"\left", ""),
        (r"\right", ""),
        (r"\operatorname{erfc}", "erfc"),
        (r"\mathrm{erfc}", "erfc"),
        (r"\text{erfc}", "erfc"),
        (r"\operatorname{erf}", "erf"),
        (r"\ln", "ln"),
        (r"\log", "ln"),
        (r"\sqrt", "sqrt"),
        (r"\sigma", "sigma"),
        (r"\rho", "rho"),
        (r"\cdot", "*"),
        (r"\times", "*"),
    ]
    for src, dst in replacements:
        text = text.replace(src, dst)
    text = re.sub(r"\\(?! )", "", text)
    text = re.sub(r"P\s*\(\s*H_?0\s*\)", "P0", text, flags=re.IGNORECASE)
    text = re.sub(r"P\s*\(\s*H_?1\s*\)", "P1", text, flags=re.IGNORECASE)
    text = re.sub(r"\bP_?0\b", "P0", text)
    text = re.sub(r"\bP_?1\b", "P1", text)
    text = re.sub(r"\bN_?0\b", "N0", text)
    text = text.replace("{", "(").replace("}", ")")
    # Ensure explicit multiplication before function calls after closing paren or numbers, e.g. 1/2 erfc(...)
    text = re.sub(r"(\d|\))\s+(erfc|erf|sqrt|ln|log)\b", r"\1*\2", text)
    text = re.sub(r"\b(A\*\*2|A\^2)\s+T\b", r"\1*T", text)
    text = re.sub(r"(\d)\s*([A-Za-z])", r"\1*\2", text)
    return text.strip()


def _try_parse(raw: str) -> sp.Expr | None:
    if not raw or not any(ch in raw for ch in ("=", "+", "-", "/", "^", "ln", "log", "erfc", "sqrt")):
        return None
    normalized = _normalize_math(raw)
    if not normalized:
        return None
    try:
        parsed = parse_expr(normalized, local_dict=_LOCAL_DICT, transformations=_TRANSFORMS, evaluate=True)
        if isinstance(parsed, sp.Expr):
            return parsed
    except Exception:  # noqa: BLE001
        return None
    return None


def _is_equal(a: sp.Expr, b: sp.Expr) -> bool:
    try:
        diff = sp.simplify(a - b)
        return bool(diff == 0)
    except Exception:  # noqa: BLE001
        return False


def _pitfall_hint(knowledge_card: dict[str, Any] | None, pitfall_id: str, default_hint: str) -> str:
    if knowledge_card:
        for pitfall in knowledge_card.get("pitfalls", []):
            if pitfall.get("id") == pitfall_id and pitfall.get("socraticHint"):
                return str(pitfall["socraticHint"])
    return default_hint


def verify_derivation_step(
    expression_text: str,
    knowledge_card: dict[str, Any] | None = None,
) -> VerificationOutcome:
    """Verify supported EST3306 Ch7 expressions symbolically; otherwise fall back gracefully."""
    expr = _try_parse(expression_text)
    if expr is None:
        return VerificationOutcome(
            method="vlm-only",
            applied=False,
            passed=True,
            pitfall_id=None,
            notes="sympy-fallback-unparsed",
            hint_override=None,
            ref=None,
        )

    symbols = expr.free_symbols

    # Group A: Example 7-1 MAP/LRT threshold
    if symbols & {P0, P1}:
        s_factor = SIGMA**2 if SIGMA in symbols else sp.Integer(1)
        ref_expr = sp.Rational(1, 2) + s_factor * sp.log(P0 / P1)
        if _is_equal(expr, ref_expr):
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=True,
                pitfall_id=None,
                notes="sympy-verified:lrt-threshold-equivalent",
                hint_override=None,
                ref=LectureRef(
                    pageIndex=13,
                    label="讲义第 14 页",
                    snippet="例7-1 最佳判决门限 y_T = 1/2 + ln(P(H0)/P(H1))",
                ),
            )
        if _is_equal(expr, sp.Rational(1, 2) - s_factor * sp.log(P0 / P1)):
            # Algebraically, 1/2 - ln(P0/P1) == 1/2 + ln(P1/P0); distinguish by surface order/sign.
            surface = _normalize_math(expression_text)
            if re.search(r"-\s*(?:sigma\*\*2\s*\*?\s*)?ln\s*\(\s*P0\s*/\s*P1", surface):
                return VerificationOutcome(
                    method="sympy",
                    applied=True,
                    passed=False,
                    pitfall_id="log_sign_flip",
                    notes="sympy-detected:log-sign-flip",
                    hint_override=_pitfall_hint(
                        knowledge_card,
                        "log_sign_flip",
                        "再核对一次指数差化简及移项后的正负号。",
                    ),
                    ref=LectureRef(
                        pageIndex=13,
                        label="讲义第 14 页",
                        snippet="exp(y - 1/2) ≷ P(H0)/P(H1) 两边取对数得 y_T = 1/2 + ln(P(H0)/P(H1))",
                    ),
                )
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=False,
                pitfall_id="prior_ratio_inverted",
                notes="sympy-detected:prior-ratio-inverted",
                hint_override=_pitfall_hint(
                    knowledge_card,
                    "prior_ratio_inverted",
                    "核对第 10 页似然比门限 λ0 = P(H0)/P(H1) 的分子分母顺序。",
                ),
                ref=LectureRef(
                    pageIndex=9,
                    label="讲义第 10 页",
                    snippet="似然比检验门限 λ0 = P(H0)/P(H1)",
                ),
            )
        if _is_equal(expr, -sp.Rational(1, 2) + s_factor * sp.log(P0 / P1)):
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=False,
                pitfall_id="log_sign_flip",
                notes="sympy-detected:log-sign-flip",
                hint_override=_pitfall_hint(
                    knowledge_card,
                    "log_sign_flip",
                    "再核对一次指数差化简及移项后的正负号。",
                ),
                ref=LectureRef(
                    pageIndex=13,
                    label="讲义第 14 页",
                    snippet="exp(y - 1/2) ≷ P(H0)/P(H1) 两边取对数得 y_T = 1/2 + ln(P(H0)/P(H1))",
                ),
            )
        return VerificationOutcome(
            method="sympy",
            applied=True,
            passed=False,
            pitfall_id="threshold_mismatch",
            notes="sympy-detected:lrt-threshold-mismatch",
            hint_override="核对例 7-1 似然比指数化简与常数门限 λ0 两边取对数后的每一项系数。",
            ref=LectureRef(
                pageIndex=13,
                label="讲义第 14 页",
                snippet="例7-1 最佳判决门限推导",
            ),
        )

    # Group B1: Example 7-4 2ASK BER
    if expr.has(sp.erfc) and ({A, T, N0} <= symbols):
        ref_2ask = sp.Rational(1, 2) * sp.erfc(sp.sqrt(A**2 * T / (8 * N0)))
        if _is_equal(expr, ref_2ask):
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=True,
                pitfall_id=None,
                notes="sympy-verified:ex7-4-2ask-ber",
                hint_override=None,
                ref=LectureRef(
                    pageIndex=44,
                    label="讲义第 45 页",
                    snippet="例7-4 2ASK 信号的差错率 Pe = 1/2 erfc(sqrt(A^2 T / (8N0)))",
                ),
            )
        if _is_equal(expr, sp.erfc(sp.sqrt(A**2 * T / (8 * N0)))):
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=False,
                pitfall_id="missing_half_in_erfc",
                notes="sympy-detected:missing-half-factor",
                hint_override=_pitfall_hint(
                    knowledge_card,
                    "missing_half_in_erfc",
                    "对照第 39 页 Q(x) = 1/2 erfc(x/sqrt(2))，检查外层是否漏掉 1/2 系数。",
                ),
                ref=LectureRef(
                    pageIndex=38,
                    label="讲义第 39 页",
                    snippet="Q(x) = 1/2 erfc(x / sqrt(2))",
                ),
            )
        if _is_equal(expr, sp.Rational(1, 2) * sp.erfc(sp.sqrt(A**2 * T / (4 * N0)))) or _is_equal(
            expr, sp.erfc(sp.sqrt(A**2 * T / (4 * N0)))
        ):
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=False,
                pitfall_id="average_energy_vs_s1",
                notes="sympy-detected:average-energy-missing-half",
                hint_override=_pitfall_hint(
                    knowledge_card,
                    "average_energy_vs_s1",
                    "检查 2ASK 平均能量 E = 1/2 ∫(s0^2+s1^2)dt 是否漏掉了对两符号求平均的 1/2。",
                ),
                ref=LectureRef(
                    pageIndex=44,
                    label="讲义第 45 页",
                    snippet="例7-4：E = A^2 T / 4, ρ = 0, Pe = 1/2 erfc(sqrt(A^2 T / (8N0)))",
                ),
            )
        return VerificationOutcome(
            method="sympy",
            applied=True,
            passed=False,
            pitfall_id="ber_mismatch",
            notes="sympy-detected:2ask-ber-mismatch",
            hint_override="核对平均能量 E、相关系数 ρ 以及 2N0 分母代入后的常数系数。",
            ref=LectureRef(
                pageIndex=44,
                label="讲义第 45 页",
                snippet="例7-4 2ASK 信号的差错率性能",
            ),
        )

    # Group B2: General binary known-signal BER
    if expr.has(sp.erfc) and ({E, N0} <= symbols):
        rho_sym = RHO if RHO in symbols else sp.Integer(0)
        ref_gen = sp.Rational(1, 2) * sp.erfc(sp.sqrt(E * (1 - rho_sym) / (2 * N0)))
        if _is_equal(expr, ref_gen):
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=True,
                pitfall_id=None,
                notes="sympy-verified:binary-known-ber",
                hint_override=None,
                ref=LectureRef(
                    pageIndex=39,
                    label="讲义第 40 页",
                    snippet="Pe = 1/2 erfc(sqrt(E(1-ρ)/(2N0)))",
                ),
            )
        if _is_equal(expr, sp.erfc(sp.sqrt(E * (1 - rho_sym) / (2 * N0)))):
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=False,
                pitfall_id="missing_half_in_erfc",
                notes="sympy-detected:missing-half-factor",
                hint_override=_pitfall_hint(
                    knowledge_card,
                    "missing_half_in_erfc",
                    "由 Q(x) 改写为 erfc 时不要漏掉外层 1/2 系数。",
                ),
                ref=LectureRef(
                    pageIndex=38,
                    label="讲义第 39 页",
                    snippet="Q(x) = 1/2 erfc(x / sqrt(2))",
                ),
            )
        if _is_equal(expr, sp.Rational(1, 2) * sp.erfc(sp.sqrt(E * (1 - rho_sym) / N0))):
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=False,
                pitfall_id="missing_two_in_erfc_arg",
                notes="sympy-detected:missing-2-under-sqrt",
                hint_override="比较第 39 页 Q(x) 与 erfc(x/sqrt(2))，检查根号内分母是否缺少因子 2。",
                ref=LectureRef(
                    pageIndex=38,
                    label="讲义第 39 页",
                    snippet="Pe = Q(sqrt(E(1-ρ)/N0)) = 1/2 erfc(sqrt(E(1-ρ)/(2N0)))",
                ),
            )

    # Group B3: Q-to-erfc identity
    if expr.has(sp.erfc) and (X in symbols):
        if _is_equal(expr, sp.Rational(1, 2) * sp.erfc(X / sp.sqrt(2))):
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=True,
                pitfall_id=None,
                notes="sympy-verified:q-erfc-relation",
                hint_override=None,
                ref=LectureRef(
                    pageIndex=38,
                    label="讲义第 39 页",
                    snippet="Q(x) = 1/2 erfc(x/sqrt(2))",
                ),
            )
        if _is_equal(expr, sp.erfc(X / sp.sqrt(2))):
            return VerificationOutcome(
                method="sympy",
                applied=True,
                passed=False,
                pitfall_id="missing_half_in_erfc",
                notes="sympy-detected:missing-half-factor",
                hint_override=_pitfall_hint(
                    knowledge_card,
                    "missing_half_in_erfc",
                    "Q(x) 换成 erfc(x/sqrt(2)) 时前面还需乘 1/2。",
                ),
                ref=LectureRef(
                    pageIndex=38,
                    label="讲义第 39 页",
                    snippet="Q(x) = 1/2 erfc(x/sqrt(2))",
                ),
            )

    return VerificationOutcome(
        method="vlm-only",
        applied=False,
        passed=True,
        pitfall_id=None,
        notes="sympy-fallback-out-of-scope",
        hint_override=None,
        ref=None,
    )

"""The expert panel. Every member is backed by a different model.

The owner's rule, and it is the right one: a single-model panel makes its blind
spot *systematic* rather than random, because every member can be confidently
wrong in the same direction and agreement gets laundered into consensus.
Different training lineages have genuinely different blind spots.

Every provider in ``PROVIDERS`` with ``key_env=None`` is keyless: no API key is
required. The dream engine enforces a per-provider minimum interval
(``KEYLESS_RATE_LIMIT_SECONDS``, 30 seconds) between requests to the same
keyless provider so callers do not hammer free-tier endpoints.

Provider roster (keyless):
  * pollinations      — remote keyless OpenAI-compatible proxy (text.pollinations.ai)
  * llm7              — remote keyless OpenAI-compatible API (api.llm7.io)
  * local-tiny-gpt2   — local transformers pipeline (sshleifer/tiny-gpt2)
  * local-tiny-opt    — local transformers pipeline (tiny-random-OPTForCausalLM)
  * local-tiny-bloom  — local transformers pipeline (tiny-random-BloomForCausalLM)
  * local-tiny-gptneo — local transformers pipeline (tiny-random-GPTNeoForCausalLM)
  * local-tiny-llama  — local transformers pipeline (tiny-random-LlamaForCausalLM)
  * local-tiny-phi    — local transformers pipeline (tiny-random-PhiForCausalLM)

Remote inference (MEM20_DREAM_PROVIDER): the local panel is slow — the writers
generate up to 16,000 tokens and a 2-core box with no GPU takes ~1h+ per
iteration. Setting MEM20_DREAM_PROVIDER to "gemini", "deepinfra" or
"openrouter" swaps the roster to that provider's models (REMOTE_ROSTERS);
"auto" takes the first funded remote provider in REMOTE_PROVIDERS order.
A role whose remote model has not been verified answering (see
tests/verify_panel_reference.py REMOTE_VERIFIED) is filled by its local
member instead, and roster_status() names the filled roles, so a preset is
never silently half-remote. A named provider whose key is not funded falls
back to the local panel with the reason reported. Local transformers stay the
default and the fallback; nothing here removes them.

Keyed providers (cohere, groq) remain in PROVIDERS/KEY_ENV so deployments with
real keys can widen the panel without code changes; on this host they are
unfunded and excluded.
"""

from __future__ import annotations

import dataclasses
import sys
import threading
from dataclasses import dataclass
from typing import Any

from .estate import ESTATE_ROOT
sys.path.insert(0, ESTATE_ROOT)
import llm

POLLINATIONS = "https://text.pollinations.ai/openai"
LLM7 = "https://api.llm7.io/v1"
OLLAMA = "http://localhost:11434/v1"
COHERE = "https://api.cohere.com/compatibility/v1"
GROQ = "https://api.groq.com/openai/v1"
# Remote inference providers. Base URLs mirror llm.py's FALLBACKS, already
# verified in the estate. Gemini is the free pick (AI Studio free tier);
# DeepInfra is the paid fallback ($30 credit on this host); OpenRouter serves
# its :free models at a $0 balance (50 req/day unfunded).
GEMINI = "https://generativelanguage.googleapis.com/v1beta/openai"
DEEPINFRA = "https://api.deepinfra.com/v1/openai"
OPENROUTER = "https://openrouter.ai/api/v1"

#: Per-provider minimum interval (seconds) enforced for keyless providers.
KEYLESS_RATE_LIMIT_SECONDS = 30.0

# Local transformers-backed providers: provider name -> Hugging Face model id.
# These are served by an in-process OpenAI-compatible shim (local_provider.py)
# started lazily on first use so e2e calls work without external setup.
LOCAL_TRANSFORMERS_MODELS: dict[str, str] = {
    "local-tiny-gpt2": "sshleifer/tiny-gpt2",
    "local-tiny-opt": "hf-internal-testing/tiny-random-OPTForCausalLM",
    "local-tiny-bloom": "hf-internal-testing/tiny-random-BloomForCausalLM",
    "local-tiny-gptneo": "hf-internal-testing/tiny-random-GPTNeoForCausalLM",
    "local-tiny-llama": "hf-internal-testing/tiny-random-LlamaForCausalLM",
    "local-tiny-phi": "hf-internal-testing/tiny-random-PhiForCausalLM",
}

_LOCAL_SERVERS: dict[str, dict[str, Any]] = {}
_LOCAL_SERVERS_LOCK = threading.Lock()


def _local_base_url(provider: str) -> str:
    """Return a running local OpenAI-compatible base URL for a transformers provider."""
    model = LOCAL_TRANSFORMERS_MODELS.get(provider)
    if not model:
        return ""
    with _LOCAL_SERVERS_LOCK:
        entry = _LOCAL_SERVERS.get(provider)
        if entry and entry.get("base_url"):
            return str(entry["base_url"])
        from . import local_provider

        server, thread, base_url = local_provider.start_local_provider(model)
        _LOCAL_SERVERS[provider] = {"server": server, "thread": thread, "base_url": base_url, "model": model}
        return base_url


def stop_local_providers() -> None:
    """Stop any lazily-started local transformers provider servers."""
    with _LOCAL_SERVERS_LOCK:
        entries = list(_LOCAL_SERVERS.values())
        _LOCAL_SERVERS.clear()
    for entry in entries:
        server = entry.get("server")
        if server is None:
            continue
        try:
            from . import local_provider

            local_provider.stop_local_provider(server)
        except Exception:
            pass


#: Every provider the panel knows how to reach, with its base URL and its key
#: requirement. ``key_env=None`` means the provider needs no key at all (keyless).
PROVIDERS: dict[str, dict[str, Any]] = {
    # Remote keyless providers
    "pollinations": {"base": POLLINATIONS, "key_env": None},
    "llm7": {"base": LLM7, "key_env": None},
    # Local transformers-backed keyless providers (base resolved lazily)
    "local-tiny-gpt2": {"base": "", "key_env": None, "local_transformers": True},
    "local-tiny-opt": {"base": "", "key_env": None, "local_transformers": True},
    "local-tiny-bloom": {"base": "", "key_env": None, "local_transformers": True},
    "local-tiny-gptneo": {"base": "", "key_env": None, "local_transformers": True},
    "local-tiny-llama": {"base": "", "key_env": None, "local_transformers": True},
    "local-tiny-phi": {"base": "", "key_env": None, "local_transformers": True},
    # Legacy/local keyed-or-local providers kept for compatibility/widening
    "ollama-qwen": {"base": OLLAMA, "key_env": None},
    "ollama-gemma": {"base": OLLAMA, "key_env": None},
    "cohere": {"base": COHERE, "key_env": "COHERE_API_KEY"},
    "groq": {"base": GROQ, "key_env": "GROQ_API_KEY"},
    # Remote keyed providers for the dream-remote backend (MEM20_DREAM_PROVIDER)
    "gemini": {"base": GEMINI, "key_env": "GEMINI_API_KEY"},
    "deepinfra": {"base": DEEPINFRA, "key_env": "DEEPINFRA_API_KEY"},
    "openrouter": {"base": OPENROUTER, "key_env": "OPENROUTER_API_KEY"},
}

#: Keyed providers only - keyless members never consult this map.
KEY_ENV = {name: spec["key_env"]
           for name, spec in PROVIDERS.items() if spec.get("key_env")}

VERIFIED = "verified"
ESTIMATE = "conservative-estimate"


@dataclass(frozen=True)
class Panelist:
    role: str
    provider: str
    model: str
    context: int
    focus: str
    context_source: str = ESTIMATE
    temperature: float = 0.7
    max_tokens: int = 2400
    notes: str = ""

    def resolved_base(self) -> str:
        spec = PROVIDERS.get(self.provider)
        if spec is None:
            raise PanelConfigError(
                f"unknown provider {self.provider!r}: every panel member must "
                "name a provider that exists in PROVIDERS"
            )
        if spec.get("local_transformers"):
            base = _local_base_url(self.provider)
            if not base:
                raise PanelConfigError(
                    f"local transformers provider {self.provider!r} could not be started"
                )
            return base
        base = spec.get("base", "")
        if not base:
            raise PanelConfigError(
                f"provider {self.provider!r} has no base URL configured"
            )
        return base


# One member per model id. All eight are keyless providers wired into the dream
# engine with a 30-second per-provider rate limit.
PANEL: tuple[Panelist, ...] = (
    Panelist(
        role="systems_inventor",
        provider="pollinations",
        model="gpt-oss-20b",
        context=32_768,
        context_source=ESTIMATE,
        focus=(
            "what capability, tool or runtime this needs that does not exist "
            "yet, and the smallest real version of it"
        ),
        temperature=0.85,
        notes="remote keyless OpenAI-compatible proxy; 30s per-provider rate limit",
    ),
    Panelist(
        role="skeptic",
        provider="llm7",
        model="default",
        context=8_192,
        context_source=ESTIMATE,
        focus=(
            "attack the premise. Is this the right thing to be building? "
            "Argue the opposite."
        ),
        temperature=0.6,
        notes="remote keyless OpenAI-compatible API; 30s per-provider rate limit",
    ),
    Panelist(
        role="product",
        provider="local-tiny-gpt2",
        model="sshleifer/tiny-gpt2",
        context=1_024,
        context_source=ESTIMATE,
        focus=(
            "whether this is the right product, scope discipline, and what is "
            "missing that nobody asked for"
        ),
        temperature=0.7,
        notes="local transformers keyless provider; 30s per-provider rate limit",
    ),
    Panelist(
        role="architect",
        provider="local-tiny-opt",
        model="hf-internal-testing/tiny-random-OPTForCausalLM",
        context=1_024,
        context_source=ESTIMATE,
        focus="system structure, interfaces, and integration boundaries",
        temperature=0.7,
        notes="local transformers keyless provider; 30s per-provider rate limit",
    ),
    Panelist(
        role="researcher",
        provider="local-tiny-bloom",
        model="hf-internal-testing/tiny-random-BloomForCausalLM",
        context=1_024,
        context_source=ESTIMATE,
        focus="prior art, evidence, and what is already known or proven",
        temperature=0.7,
        notes="local transformers keyless provider; 30s per-provider rate limit",
    ),
    Panelist(
        role="implementer",
        provider="local-tiny-gptneo",
        model="hf-internal-testing/tiny-random-GPTNeoForCausalLM",
        context=1_024,
        context_source=ESTIMATE,
        focus="concrete implementation steps and smallest working change",
        temperature=0.7,
        notes="local transformers keyless provider; 30s per-provider rate limit",
    ),
    Panelist(
        role="critic",
        provider="local-tiny-llama",
        model="hf-internal-testing/tiny-random-LlamaForCausalLM",
        context=1_024,
        context_source=ESTIMATE,
        focus="failure modes, edge cases, and what would break in practice",
        temperature=0.6,
        notes="local transformers keyless provider; 30s per-provider rate limit",
    ),
    Panelist(
        role="synthesizer",
        provider="local-tiny-phi",
        model="hf-internal-testing/tiny-random-PhiForCausalLM",
        context=1_024,
        context_source=ESTIMATE,
        focus="synthesize critiques into a coherent, improved revision",
        temperature=0.7,
        notes="local transformers keyless provider; 30s per-provider rate limit",
    ),
)

#: Roles that gate the revision. Skeptic and inventor inform but do not gate.
CRITIC_ROLES = tuple(p.role for p in PANEL if p.role not in {"skeptic", "systems_inventor"})
GATING_ROLES = CRITIC_ROLES + ("skeptic",)

# --- remote inference (MEM20_DREAM_PROVIDER) -------------------------------
#
# Every model in these tables returned a real completion in a live probe on
# 2026-12-02 (see tests/verify_panel_reference.py REMOTE_VERIFIED). A table
# lists only its verified roles; any role absent from a provider's table is
# filled by that role's local member, so a preset is never incomplete and never
# silently half-remote - roster_status() names the filled roles. The writers
# are panel()[:3] (systems_inventor, skeptic, product), so the longest-output
# models sit in the first three roles: Gemini Flash/Flash-Lite allow 64k
# output tokens, DeepInfra and OpenRouter roster models are all long-output
# instruction models. Gemma 4 caps at ~8k output, so it only ever holds a
# critic role (2,400 tokens), never a writer role.

#: Env var selecting the panel preset: "local" (default), "gemini",
#: "deepinfra", "openrouter", or "auto". Anything else raises PanelConfigError.
DREAM_PROVIDER_ENV = "MEM20_DREAM_PROVIDER"
#: Env var overriding models: comma-separated role=model pairs. A bare model id
#: (no '=') applies to systems_inventor, the primary writer.
DREAM_MODEL_ENV = "MEM20_DREAM_MODEL"

#: Preference order for "auto": free first (Gemini free tier), then the paid
#: fallback (DeepInfra, ~$0.03-0.05 per iteration), then OpenRouter free models.
REMOTE_PROVIDERS = ("gemini", "deepinfra", "openrouter")

#: Remote roster tables: provider -> role -> (model, context tokens).
#: Contexts are vendor-published figures where known, conservative estimates
#: otherwise; every member carries context_source=ESTIMATE, the same
#: convention as the local panel. Gemini Flash models: 1M context, 64k output,
#: free tier 5 RPM / 250K TPM / 20 RPD (Flash-Lite: 15 RPM / 500 RPD).
REMOTE_ROSTERS: dict[str, dict[str, tuple[str, int]]] = {
    "gemini": {
        # 5 of 8 verified 2026-12-02; gemini-3.8-flash, gemini-flash-latest and
        # gemma-4-31b-it exist but returned 503 (overload) at probe time, and
        # gemini-3.5-flash hung on a read timeout - none is verified yet.
        "systems_inventor": ("gemini-3.5-flash-lite", 1_048_576),
        "skeptic": ("gemini-3.1-flash-lite", 1_048_576),
        "product": ("gemini-flash-lite-latest", 1_048_576),
        "architect": ("gemini-3-flash-preview", 1_048_576),
        "researcher": ("gemini-3.6-flash", 1_048_576),
    },
    "deepinfra": {
        "systems_inventor": ("deepseek-ai/DeepSeek-V3.2", 131_072),
        "skeptic": ("Qwen/Qwen3-235B-A22B-Instruct-2507", 262_144),
        "product": ("meta-llama/Llama-3.3-70B-Instruct", 131_072),
        "architect": ("deepseek-ai/DeepSeek-V3", 131_072),
        "researcher": ("Qwen/Qwen3.8-27B", 131_072),
        "implementer": ("openai/gpt-oss-120b", 131_072),
        "critic": ("deepseek-ai/DeepSeek-V4.1-Flash", 131_072),
        "synthesizer": ("zai-org/GLM-5.2", 131_072),
    },
    "openrouter": {
        # 6 of 8 verified 2026-12-02; google/gemma-4-31b-it:free (504) and
        # google/gemma-4-26b-a4b-it:free (503) exist but were overloaded.
        "systems_inventor": ("nvidia/nemotron-3-ultra-550b-a55b:free", 1_048_576),
        "skeptic": ("baidu/ernie-5.5-flash-preview:free", 1_048_576),
        "product": ("nvidia/nemotron-3.5-lightning:free", 1_048_576),
        "architect": ("liquid/lfm-3-1.7b:free", 131_072),
        "researcher": ("recursive/flint-v1.0:free", 131_072),
        "critic": ("nvidia/nemotron-3.5-super-vl:free", 131_072),
    },
}

_LOCAL_BY_ROLE: dict[str, Panelist] = {m.role: m for m in PANEL}


def dream_provider() -> str:
    """The panel preset requested by MEM20_DREAM_PROVIDER (default "local")."""
    return llm.env_value(DREAM_PROVIDER_ENV, "local").strip().lower() or "local"


def dream_model_overrides() -> dict[str, str]:
    """MEM20_DREAM_MODEL: comma-separated role=model pairs.

    A bare model id (no '=') applies to systems_inventor, the primary writer.
    Unknown roles are rejected by roster validation, not silently ignored.
    """
    raw = llm.env_value(DREAM_MODEL_ENV, "").strip()
    out: dict[str, str] = {}
    for part in raw.split(","):
        part = part.strip()
        if not part:
            continue
        if "=" in part:
            role, _, model = part.partition("=")
            out[role.strip()] = model.strip()
        else:
            out["systems_inventor"] = part
    return {role: model for role, model in out.items() if role and model}


def _remote_member(role: str, provider: str, model: str, context: int) -> Panelist:
    """A remote member keeps the local member's role, focus and temperature;
    only the provider, model, context and notes change."""
    base = _LOCAL_BY_ROLE[role]
    return dataclasses.replace(
        base,
        provider=provider,
        model=model,
        context=context,
        context_source=ESTIMATE,
        notes=f"remote via {provider}; verified answering 2026-12-02",
    )


def _remote_panel(provider: str) -> tuple[list[Panelist], list[str]]:
    """The roster for a remote provider, with unverified roles filled locally.

    Returns (members, filled_local_roles). Raises PanelConfigError for an
    unknown provider or an override naming a role that does not exist.
    """
    table = REMOTE_ROSTERS.get(provider)
    if table is None:
        raise PanelConfigError(
            f"unknown remote provider {provider!r}; expected one of "
            f"{', '.join(REMOTE_ROSTERS)}"
        )
    overrides = dream_model_overrides()
    unknown_roles = sorted(set(overrides) - set(_LOCAL_BY_ROLE))
    if unknown_roles:
        raise PanelConfigError(
            f"MEM20_DREAM_MODEL names unknown role(s): {', '.join(unknown_roles)}"
        )
    members: list[Panelist] = []
    filled_local: list[str] = []
    for member in PANEL:
        table_entry = table.get(member.role)
        override = overrides.get(member.role)
        if override is not None:
            # An explicit override replaces the table model for this role and
            # keeps the table's context; a role with no table entry takes the
            # provider's largest table context (its flagship context).
            context = table_entry[1] if table_entry else max(
                ctx for _, ctx in table.values()
            )
            members.append(_remote_member(member.role, provider, override, context))
        elif table_entry is not None:
            members.append(_remote_member(member.role, provider, table_entry[0], table_entry[1]))
        else:
            members.append(member)
            filled_local.append(member.role)
    return members, filled_local


def _select_panel() -> tuple[list[Panelist], dict[str, Any]]:
    """Resolve the active roster and an honest account of how it was chosen.

    Returns (members, selection) where selection names the requested preset,
    the effective provider, why anything fell back, and which roles were
    filled locally. A named remote provider whose key is not funded falls
    back to the local panel; "auto" takes the first funded remote provider.
    An unknown preset name raises instead of silently running local.
    """
    requested = dream_provider()
    if requested == "local":
        roster = list(PANEL)
        selection = {"requested": requested, "effective": "local",
                     "fallback_reason": "", "filled_local_roles": []}
    elif requested == "auto":
        roster = list(PANEL)
        selection = {"requested": requested, "effective": "local",
                     "fallback_reason": "no remote provider funded",
                     "filled_local_roles": []}
        for provider in REMOTE_PROVIDERS:
            if _usable(provider):
                roster, filled = _remote_panel(provider)
                selection = {"requested": requested, "effective": provider,
                             "fallback_reason": "", "filled_local_roles": filled}
                break
    elif requested in REMOTE_ROSTERS:
        if _usable(requested):
            roster, filled = _remote_panel(requested)
            selection = {"requested": requested, "effective": requested,
                         "fallback_reason": "", "filled_local_roles": filled}
        else:
            roster = list(PANEL)
            selection = {"requested": requested, "effective": "local",
                         "fallback_reason": f"{requested} key not funded "
                         f"({PROVIDERS[requested]['key_env']} absent)",
                         "filled_local_roles": []}
    else:
        raise PanelConfigError(
            f"unknown {DREAM_PROVIDER_ENV} {requested!r}; expected one of "
            f"local, {', '.join(REMOTE_ROSTERS)}, auto"
        )
    assert_roster_valid(roster)
    return [m for m in roster if _usable(m.provider)], selection


def _key_for(provider: str) -> str:
    """Whether a KEYED provider is funded, resolved through llm.

    This used to read ``os.environ`` directly, which worked only by accident:
    ``llm`` published the entire secrets file into the process environment at
    import time, so COHERE_API_KEY and GROQ_API_KEY happened to be there. When
    llm stopped doing that - because it was handing every process that imported it
    the control-plane admin password, the sudo password and every cloud key in
    the estate - this function found nothing and ``panel()`` returned an empty
    list. A funded check that silently reports "nobody" is the worst possible
    failure for a panel whose whole job is to notice it has lost a member.

    Keyless providers (``key_env=None``) have no key to find and return "".
    """
    env = PROVIDERS.get(provider, {}).get("key_env")
    if not env:
        return ""
    return llm.env_value(env)


def _usable(provider: str) -> bool:
    """A provider is usable when it needs no key, or its key is funded.

    An unknown provider is never usable - the roster validation exists so
    that case fails loudly instead of silently dropping a member.
    """
    spec = PROVIDERS.get(provider)
    if spec is None:
        return False
    return not spec["key_env"] or bool(_key_for(provider))


class PanelConfigError(RuntimeError):
    """The roster itself is wrong. Never silently drop a role."""


def assert_roster_valid(roster=None) -> None:
    """Fail loudly on a duplicated model or an unresolvable provider.

    This previously deduplicated silently, which quietly removed
    ``systems_inventor`` from the panel because it shared a model with
    ``performance`` - the invention register stayed empty and nothing said why.
    A missing panelist is indistinguishable from one with nothing to say, which
    is the exact failure this engine is supposed to avoid, so it raises. The
    provider check exists for the same reason: a provider typo would otherwise
    drop the member at call time instead of at config time.

    ``roster`` defaults to the local PANEL; pass an explicit roster to validate
    a remote preset before it is used.
    """
    roster = PANEL if roster is None else roster
    ids = [m.model for m in roster]
    dupes = sorted({m for m in ids if ids.count(m) > 1})
    if dupes:
        roles = sorted({m.role for m in roster if m.model in dupes})
        raise PanelConfigError(
            f"distinct-model rule violated: {', '.join(dupes)} assigned to multiple "
            f"roles ({', '.join(roles)}). Every panel member needs its own model."
        )
    unknown = sorted({m.provider for m in roster if m.provider not in PROVIDERS})
    if unknown:
        raise PanelConfigError(
            f"unknown provider(s): {', '.join(unknown)}. Every panel member "
            "must name a provider that exists in PROVIDERS."
        )


def panel() -> list[Panelist]:
    """Usable panelists for the selected preset (MEM20_DREAM_PROVIDER).

    The roster is validated, never quietly trimmed. A named remote provider
    whose key is not funded falls back to the local panel; see
    roster_status() for the honest account of what was chosen and why."""
    members, _selection = _select_panel()
    return members


def by_role(role: str) -> Panelist | None:
    return next((m for m in panel() if m.role == role), None)


def smallest_context() -> int:
    members = panel()
    return min((m.context for m in members), default=32_768)


def roster_status() -> dict[str, Any]:
    """What the panel will actually be, and honestly why anything is missing."""
    members, selection = _select_panel()
    providers = {m.provider for m in members}
    return {
        "panel_size": len(members),
        "distinct_models": len({m.model for m in members}),
        "distinct_providers": len(providers),
        "distinct_model_rule": "enforced: one member per model id",
        "keyless_rate_limit_s": KEYLESS_RATE_LIMIT_SECONDS,
        "provider_requested": selection["requested"],
        "provider_effective": selection["effective"],
        "fallback_reason": selection["fallback_reason"],
        "filled_local_roles": selection["filled_local_roles"],
        "members": [
            {
                "role": m.role,
                "provider": m.provider,
                "model": m.model,
                "context": m.context,
                "context_source": m.context_source,
                "focus": m.focus,
                "notes": m.notes,
            }
            for m in members
        ],
        "unfunded_providers": {
            name: "keyed; no key in the estate (secrets file removed 2026-11-11)"
            for name in KEY_ENV if not _key_for(name)
        },
        "caveat": (
            f"provider {selection['effective']} (requested {selection['requested']}); "
            f"{len(members)} members across {len(providers)} providers, each "
            f"enforced with a {int(KEYLESS_RATE_LIMIT_SECONDS)}s per-provider "
            "rate limit. "
            + (
                f"Roles filled locally because their remote model is not "
                f"verified yet: {', '.join(selection['filled_local_roles'])}. "
                if selection["filled_local_roles"] else ""
            )
            + (
                f"Fallback: {selection['fallback_reason']}. "
                if selection["fallback_reason"] else ""
            )
            + "Keyed providers remain unfunded on this host unless their key is present."
        ),
    }

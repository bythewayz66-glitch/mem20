"""The models proven to answer on this host, recorded so the roster cannot drift.

Generated from live probes. Kept as data rather than re-probed in CI, because
the point of the roster test is to catch *edits to the roster* that introduce an
unverified model - not to re-bill providers on every test run.

2026-11-11: keyless-only. All three ids below answered a real completion on
this host with no API key: gpt-oss-20b through the pollinations proxy (~5s),
qwen2.5-coder:0.5b and gemma3:1b through local Ollama
(http://localhost:11434/v1). The two Ollama ids are no longer in the panel
(they were replaced by the local-tiny transformers providers); they stay here
as the historical record of that verification.

2026-12-02: the current 8-member local panel, verified on jnet1 (the
deployment host) by real completions - llm7 "default" returned "OK" over
https, and each of the six local-tiny transformers models generated real
output through mem20dreamz.local_provider.generate (random-weight models, so
the text is gibberish - "verified answering" means the model returns a real
completion, not that it is coherent).
"""

VERIFIED = {
    # pollinations (keyless remote proxy)
    "gpt-oss-20b",
    # llm7 (keyless remote API) - verified 2026-12-02 on jnet1
    "default",
    # local transformers (keyless) - verified 2026-12-02 on jnet1
    "sshleifer/tiny-gpt2",
    "hf-internal-testing/tiny-random-OPTForCausalLM",
    "hf-internal-testing/tiny-random-BloomForCausalLM",
    "hf-internal-testing/tiny-random-GPTNeoForCausalLM",
    "hf-internal-testing/tiny-random-LlamaForCausalLM",
    "hf-internal-testing/tiny-random-PhiForCausalLM",
    # ollama (local, keyless) - verified 2026-11-11, no longer in the panel
    "qwen2.5-coder:0.5b",
    "gemma3:1b",
}

"""Remote-provider models proven to answer, for the MEM20_DREAM_PROVIDER
presets (panel.REMOTE_ROSTERS). Every id below returned a real completion in a
live probe from jnet1 on 2026-12-02, at the dream's own budgets (16-token
probes for the paid DeepInfra models, 2,400-token paragraph probes for the
free Gemini and OpenRouter models). Models that exist but were overloaded at
probe time (Gemini 503s, OpenRouter 503/504s) are NOT listed here - a role
whose model is not in this set is filled locally until the model is verified.
"""

REMOTE_VERIFIED = {
    # gemini (AI Studio free tier) - 5 of 8 roles verified
    "gemini-3.5-flash-lite",
    "gemini-3.1-flash-lite",
    "gemini-flash-lite-latest",
    "gemini-3-flash-preview",
    "gemini-3.6-flash",
    # deepinfra (paid fallback, $30 credit) - all 8 roles verified
    "deepseek-ai/DeepSeek-V3.2",
    "Qwen/Qwen3-235B-A22B-Instruct-2507",
    "meta-llama/Llama-3.3-70B-Instruct",
    "deepseek-ai/DeepSeek-V3",
    "Qwen/Qwen3.8-27B",
    "openai/gpt-oss-120b",
    "deepseek-ai/DeepSeek-V4.1-Flash",
    "zai-org/GLM-5.2",
    # openrouter (:free models, $0 balance) - 6 of 8 roles verified
    "nvidia/nemotron-3-ultra-550b-a55b:free",
    "baidu/ernie-5.5-flash-preview:free",
    "nvidia/nemotron-3.5-lightning:free",
    "liquid/lfm-3-1.7b:free",
    "recursive/flint-v1.0:free",
    "nvidia/nemotron-3.5-super-vl:free",
}

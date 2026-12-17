"""Tests for mem20botz.

The IRC protocol, the command router, the identity gate and the secret masker
are all exercised without a server: the client is fed literal protocol lines,
which is the only way to test a parser honestly. A fake that "behaves like IRC"
can only prove it agrees with the author's idea of IRC.

Work state lives in fleetz; no test can reach the live room or the IRC
daemon on :6667.
"""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from mem20botz import (  # noqa: E402
    AgentzBot, CrewBot, Identity, Message, RelayBot,
    identify, mask_secrets, operator_card, parse_command, parse_line,
)

class TestPackaging(unittest.TestCase):
    def test_version(self):
        import mem20botz
        self.assertIsInstance(mem20botz.__version__, str)
        self.assertTrue(mem20botz.__version__)

    def test_exports_importable(self):
        import mem20botz
        for name in mem20botz.__all__:
            self.assertTrue(hasattr(mem20botz, name), name)

    def test_module_entry(self):
        import subprocess
        r = subprocess.run([sys.executable, "-m", "mem20botz", "--version"],
                           capture_output=True, text=True, cwd="/tmp",
                           timeout=60)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("mem20botz", r.stdout)


class TestProtocolParsing(unittest.TestCase):
    def test_privmsg_with_text(self):
        m = parse_line(":bob!~b@127.0.0.1 PRIVMSG #mem20 :hello world")
        self.assertEqual(m.command, "PRIVMSG")
        self.assertEqual(m.nick, "bob")
        self.assertEqual(m.target, "#mem20")
        self.assertEqual(m.text, "hello world")
        self.assertTrue(m.is_channel)

    def test_colon_inside_text_is_kept(self):
        m = parse_line(":a!b@c PRIVMSG #x :see http://host:8080/p?q=1:2")
        self.assertIn("http://host:8080/p?q=1:2", m.text)

    def test_numeric_has_no_nick(self):
        m = parse_line(":server 001 nick :Welcome")
        self.assertEqual(m.command, "001")
        self.assertEqual(m.nick, "")
        self.assertIn("Welcome", m.text)

    def test_blank_line_is_none(self):
        self.assertIsNone(parse_line(""))
        self.assertIsNone(parse_line("   "))

    def test_private_message_is_not_channel(self):
        m = parse_line(":bob!~b@h PRIVMSG carol :psst")
        self.assertFalse(m.is_channel)

    def test_channel_prefixes(self):
        for ch in ("#a", "&b", "+c", "!d"):
            self.assertTrue(parse_line(f":a!b@c PRIVMSG {ch} :x").is_channel)

    def test_command_parsing(self):
        self.assertEqual(parse_command("!accept abc123"), ("accept", "abc123"))
        self.assertEqual(parse_command("!done abc why not"),
                         ("done", "abc why not"))
        self.assertEqual(parse_command("!JOBS"), ("jobs", ""))
        self.assertIsNone(parse_command("hello"))
        self.assertIsNone(parse_command(""))

    def test_command_with_no_args(self):
        self.assertEqual(parse_command("!status"), ("status", ""))


class TestIdentity(unittest.TestCase):
    def test_operator_is_recognised(self):
        self.assertTrue(identify("jayson").is_operator)
        self.assertTrue(identify("JAYSON").is_operator)

    def test_crew_is_recognised(self):
        for nick in ("agentz", "crewbot", "relay", "muse",
                     "bigpickle", "nemotron3ultra", "opencode"):
            self.assertTrue(identify(nick).is_crew, nick)
            self.assertFalse(identify(nick).is_operator, nick)

    def test_stranger_is_a_guest(self):
        who = identify("randomperson")
        self.assertEqual(who.role, "guest")
        self.assertFalse(who.is_crew)

    def test_guest_may_not_take_work(self):
        who = identify("randomperson")
        self.assertFalse(who.may("accept"))
        self.assertFalse(who.may("done"))

    def test_crew_may_take_and_report_work(self):
        who = identify("nemotron3ultra")
        self.assertTrue(who.may("accept"))
        self.assertTrue(who.may("done"))
        self.assertTrue(who.may("jobs"))

    def test_crew_may_not_run_privileged(self):
        who = identify("nemotron3ultra")
        self.assertFalse(who.may("run"))
        self.assertFalse(who.may("crew"))

    def test_operator_may_run_privileged(self):
        who = identify("jayson")
        self.assertTrue(who.may("run"))
        self.assertTrue(who.may("crew"))

    def test_read_only_commands_are_open_to_all(self):
        for nick in ("jayson", "nemotron3ultra", "randomperson"):
            who = identify(nick)
            self.assertTrue(who.may("about"), nick)
            self.assertTrue(who.may("whoami"), nick)

    def test_operator_card_names_jayson(self):
        card = operator_card()
        self.assertIn("Jayson", card)
        self.assertIn("owner", card)
        # It must say how to address him, so a bot does not call him "bot".
        self.assertIn("address as", card)

    def test_identity_describe_mentions_role(self):
        self.assertIn("operator", identify("jayson").describe())
        self.assertIn("guest", identify("nobody").describe())


class TestSecretMasking(unittest.TestCase):
    def test_openai_key_is_masked(self):
        out = mask_secrets("key sk-abcdefghijklmnopqrstuvwx here")
        self.assertNotIn("abcdefghijklmnopqrstuvwx", out)

    def test_github_token_is_masked(self):
        out = mask_secrets("ghp_0123456789abcdefghijABCDEFGHIJ")
        self.assertNotIn("0123456789abcdefghijABCDEFGHIJ", out)

    def test_aws_key_is_masked(self):
        out = mask_secrets("AKIAIOSFODNN7EXAMPLE")
        self.assertNotIn("IOSFODNN7EXAMPLE", out)

    def test_slack_token_is_masked(self):
        out = mask_secrets("xoxb-1234567890-abcdefghij")
        self.assertNotIn("1234567890-abcdefghij", out)

    def test_email_is_masked_but_domain_survives(self):
        out = mask_secrets("mail jayson@mem20.irc now")
        self.assertNotIn("jayson@", out)
        self.assertIn("mem20.irc", out)

    def test_ordinary_text_is_untouched(self):
        text = "the build is green, 42 tests passed"
        self.assertEqual(mask_secrets(text), text)

    def test_masking_does_not_mutate_the_input(self):
        original = "jayson@mem20.irc"
        copy = str(original)
        mask_secrets(original)
        self.assertEqual(original, copy)

    def test_every_secret_is_masked_in_one_pass(self):
        out = mask_secrets("a sk-abcdefghijklmnopqrstuvwx b AKIAIOSFODNN7EXAMPLE")
        self.assertNotIn("abcdefghijklmnopqrstuvwx", out)
        self.assertNotIn("IOSFODNN7EXAMPLE", out)


class TestSelfDescription(unittest.TestCase):
    """Every bot must be able to say what it is and where it reads from."""

    def _bots(self):
        return [AgentzBot(), CrewBot(),
                RelayBot(store=lambda **k: None)]

    def test_every_bot_describes_itself(self):
        for bot in self._bots():
            text = bot.describe()
            self.assertIn(bot.nick, text, bot.nick)

    def test_every_bot_names_its_source(self):
        for bot in self._bots():
            text = bot.describe()
            self.assertIn("reads:", text, bot.nick)
            self.assertNotEqual(bot.source_of_truth, "", bot.nick)

    def test_every_bot_has_a_purpose(self):
        for bot in self._bots():
            self.assertTrue(bot.purpose.strip(), bot.nick)
            self.assertIn(bot.purpose.strip(), bot.describe())

    def test_every_bot_lists_its_commands(self):
        for bot in self._bots():
            self.assertIn("!about", bot.describe())
            self.assertIn("!whoami", bot.describe())

    def test_agentz_names_its_cli(self):
        self.assertIn("mem20agentz", AgentzBot().source_of_truth)

    def test_crewbot_names_its_runtime(self):
        self.assertIn("mem20crewz", CrewBot().source_of_truth)

    def test_relay_says_it_is_a_reader_only(self):
        s = RelayBot().source_of_truth
        self.assertIn("never speaks", s)
        self.assertIn("masked", s)

    def test_commands_are_sorted_for_readability(self):
        # Assert the invariant, not the formatting: the listed commands must
        # appear in sorted order in the rendered text.
        bot = AgentzBot()
        text = bot.describe()
        line = text.split("commands: ")[1].splitlines()[0]
        listed = [c.strip() for c in line.split(",") if c.strip()]
        self.assertEqual(listed, sorted(listed))
        # And it must be the bot's real command set, not a stale copy.
        self.assertEqual({c.lstrip("!") for c in listed}, set(bot.commands))


class TestRelay(unittest.TestCase):
    """The relay is a scribe, not a fact store.

    Chat lines are ephemeral, so they go to a dedicated append-only transcript
    and never into grounded memory. These tests pin that contract, the masking
    on the value being stored, and the never-raise rule. The previous suite
    asserted a `memory.remember` path the relay no longer calls, which is why
    it failed against the current implementation.
    """

    def setUp(self):
        import os
        import tempfile
        from pathlib import Path
        from unittest import mock

        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self._env = mock.patch.dict(
            os.environ, {"MEM20_STORE_PATH": self._tmp.name})
        self._env.start()
        self.addCleanup(self._env.stop)
        self.transcript = Path(self._tmp.name) / "irc_transcript.jsonl"

    def _lines(self):
        import json

        if not self.transcript.exists():
            return []
        with self.transcript.open(encoding="utf-8") as handle:
            return [json.loads(line) for line in handle if line.strip()]

    def _break_transcript(self):
        """Point the store inside a regular file so mkdir cannot succeed."""
        import os
        from pathlib import Path

        blocker = Path(self._tmp.name) / "not-a-directory"
        blocker.write_text("x", encoding="utf-8")
        os.environ["MEM20_STORE_PATH"] = str(blocker / "nested")

    def test_records_a_message_in_the_transcript(self):
        r = RelayBot()
        self.assertTrue(r.record("bob", "hello crew"))
        rows = self._lines()
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["channel"], "#mem20")
        self.assertEqual(rows[0]["nick"], "bob")
        self.assertEqual(rows[0]["text"], "hello crew")
        self.assertIsInstance(rows[0]["ts"], float)
        self.assertEqual(r.stored, 1)

    def test_masks_secrets_before_storing(self):
        secret = "sk-abcdefghijklmnopqrstuvwx"
        r = RelayBot()
        self.assertTrue(r.record("bob", f"token {secret}"))
        stored = self._lines()[0]["text"]
        self.assertNotIn(secret, stored)
        self.assertNotIn("abcdefghijklmnopqrstuvwx", stored)
        self.assertIn("sk-a", stored)
        self.assertEqual(r.masked, 1)

    def test_truncates_a_long_message(self):
        from mem20botz.relay import MAX_STORE_CHARS

        r = RelayBot()
        self.assertTrue(r.record("bob", "x" * 5000))
        self.assertLessEqual(len(self._lines()[0]["text"]), MAX_STORE_CHARS)

    def test_empty_message_is_not_stored(self):
        r = RelayBot()
        self.assertFalse(r.record("bob", "   "))
        self.assertEqual(self._lines(), [])
        self.assertEqual(r.stored, 0)

    def test_a_failing_transcript_does_not_raise(self):
        self._break_transcript()
        r = RelayBot()
        # The scribe failing must never take the channel down.
        self.assertFalse(r.record("bob", "hello"))
        self.assertEqual(r.failures, 1)

    def test_warns_only_once_about_a_broken_transcript(self):
        self._break_transcript()
        said = []
        r = RelayBot()
        r.say = lambda text, target="": said.append(text)
        for _ in range(5):
            r.record("bob", "hello")
        self.assertEqual(len(said), 1)
        self.assertEqual(r.failures, 5)

    def test_transcript_appends_rather_than_overwrites(self):
        r = RelayBot()
        r.record("bob", "one")
        r.record("alice", "two")
        self.assertEqual([row["nick"] for row in self._lines()],
                         ["bob", "alice"])

    def test_status_reports_the_transcript_not_memory(self):
        r = RelayBot()
        out = r.cmd_status(None, None, "")
        self.assertIn("transcript OK", out)
        self.assertIn("written 0", out)

    def test_it_does_not_transcribe_itself(self):
        from mem20botz.irc import parse_line

        r = RelayBot()
        r.client.registered = True
        r.on_message(parse_line(
            ":relay!~r@127.0.0.1 PRIVMSG #mem20 :echo echo"))
        self.assertEqual(self._lines(), [])

    def test_private_messages_are_not_scribed(self):
        from mem20botz.irc import parse_line

        r = RelayBot()
        r.client.registered = True
        r.on_message(parse_line(":bob!~b@127.0.0.1 PRIVMSG relay :dm"))
        self.assertEqual(self._lines(), [])


class TestCommandRouting(unittest.TestCase):
    def _bot(self):
        b = AgentzBot()
        b.said = []
        b.pmmed = []
        b.say = lambda text, target="": b.said.append(text)
        b.pm = lambda nick, text: b.pmmed.append((nick, text))
        return b

    def test_a_command_in_the_channel_is_answered_in_the_channel(self):
        b = self._bot()
        b.on_message(parse_line(
            ":nemotron3ultra!~n@1 PRIVMSG #mem20 :!operator"))
        self.assertTrue(any("Jayson" in s for s in b.said))

    def test_a_command_in_a_dm_is_answered_in_a_dm(self):
        b = self._bot()
        b.on_message(parse_line(
            ":nemotron3ultra!~n@1 PRIVMSG crewbot :!operator"))
        self.assertTrue(any("Jayson" in t for _, t in b.pmmed))
        self.assertEqual(b.said, [])

    def test_a_mention_without_a_command_gets_a_pointer(self):
        b = self._bot()
        b.on_message(parse_line(
            ":nemotron3ultra!~n@1 PRIVMSG #mem20 :agentz are you there?"))
        self.assertTrue(any("!help" in s for s in b.said))
        self.assertEqual(b.mentions, 1)

    def test_a_guest_cannot_take_work(self):
        b = self._bot()
        b.on_message(parse_line(
            ":stranger!~s@1 PRIVMSG agentz :!run status"))
        self.assertTrue(any("operator-only" in s for s in b.pmmed + b.said))

    def test_a_guest_asking_whoami_is_told_truthfully(self):
        b = self._bot()
        b.on_message(parse_line(
            ":stranger!~s@1 PRIVMSG #mem20 :!whoami"))
        text = " ".join(b.said)
        self.assertIn("guest", text)
        self.assertIn("Ask jayson", text)

    def test_privileged_command_from_a_crew_member_is_refused(self):
        # `!run` is the agentz bot's command, so the gate is tested there.
        b = AgentzBot()
        said = []
        b.say = lambda text, target="": said.append(text)
        b.pm = lambda nick, text: said.append(text)
        b.on_message(parse_line(
            ":nemotron3ultra!~n@1 PRIVMSG agentz :!run status"))
        self.assertTrue(any("operator-only" in s for s in said))

    def test_privileged_command_in_the_channel_is_refused_even_for_operator(self):
        """The transcript is public; a guest could replay what they watched."""
        b = AgentzBot()
        said = []
        b.say = lambda text, target="": said.append(text)
        b.pm = lambda nick, text: said.append(text)
        b.on_message(parse_line(
            ":jayson!~j@1 PRIVMSG #mem20 :!run status"))
        self.assertTrue(any("private message" in s for s in said))

    def test_operator_may_run_a_privileged_command_in_a_dm(self):
        b = AgentzBot()
        said = []
        b.say = lambda text, target="": said.append(text)
        b.pm = lambda nick, text: said.append(text)
        b.on_message(parse_line(
            ":jayson!~j@1 PRIVMSG agentz :!run status"))
        # Allowed through to the handler: it must not be refused for identity.
        self.assertFalse(any("operator-only" in s for s in said))

    def test_a_failing_handler_is_reported_not_fatal(self):
        b = self._bot()

        def boom(bot, msg, args):
            raise RuntimeError("kaboom")
        b.commands["boom"] = boom
        b.on_message(parse_line(
            ":nemotron3ultra!~n@1 PRIVMSG #mem20 :!boom"))
        self.assertTrue(any("kaboom" in s for s in b.said))

    def test_an_unknown_command_is_ignored_silently(self):
        b = self._bot()
        b.on_message(parse_line(
            ":nemotron3ultra!~n@1 PRIVMSG #mem20 :!nonsense"))
        self.assertEqual(b.said, [])

    def test_plain_chatter_is_ignored(self):
        b = self._bot()
        b.on_message(parse_line(
            ":nemotron3ultra!~n@1 PRIVMSG #mem20 :just talking"))
        self.assertEqual(b.said, [])

    def test_help_lists_the_commands(self):
        b = self._bot()
        b.on_message(parse_line(
            ":nemotron3ultra!~n@1 PRIVMSG #mem20 :!help"))
        self.assertTrue(any("!profiles" in s for s in b.said))


class TestBoundedSubprocesses(unittest.TestCase):
    def test_a_hanging_cli_is_cut_off(self):
        from mem20botz.agent_bots import run_cli
        code, out = run_cli(["/bin/sleep", "30"], timeout=1)
        self.assertEqual(code, 124)
        self.assertIn("timed out", out)

    def test_a_missing_binary_is_reported(self):
        from mem20botz.agent_bots import run_cli
        code, out = run_cli(["/nonexistent/binary"], timeout=2)
        self.assertEqual(code, 127)

    def test_a_failing_command_is_reported_not_raised(self):
        from mem20botz.agent_bots import run_cli
        code, out = run_cli(["/bin/false"], timeout=5)
        self.assertNotEqual(code, 0)

    def test_output_is_condensed(self):
        from mem20botz.agent_bots import condense
        long = "\n".join(f"line {i}" for i in range(100))
        out = condense(long, limit=5)
        self.assertLessEqual(len(out.splitlines()), 6)
        self.assertIn("more lines", out)

    def test_empty_output_says_so(self):
        from mem20botz.agent_bots import condense
        self.assertEqual(condense("   "), "(no output)")

    def test_run_rejects_a_command_outside_the_allowlist(self):
        b = AgentzBot()
        out = b.cmd_run(None, None, "rm -rf /")  # type: ignore[arg-type]
        self.assertIn("not allowed", out)

    def test_run_allows_a_listed_command(self):
        b = AgentzBot()
        out = b.cmd_run(None, None, "status")  # type: ignore[arg-type]
        # Either the CLI answered or it is not on PATH; both are honest, and
        # neither may raise.
        self.assertTrue(out)


class TestCrew(unittest.TestCase):
    def test_crew_has_the_view_bots_and_one_per_orchestrator(self):
        """crewbot already fronts crewz, so the orchestrator bots are the
        other five runtimes: orcaz, langz, kimiz, googlez and the SDK."""
        from mem20botz.crew import Crew
        c = Crew(start_relay=True)
        self.assertEqual([b.nick for b in c.bots],
                         ["agentz", "crewbot",
                          "orca", "graph", "swarm", "adk", "sdk", "relay"])

    def test_relay_can_be_left_out(self):
        from mem20botz.crew import Crew
        c = Crew(start_relay=False)
        self.assertNotIn("relay", [b.nick for b in c.bots])

    def test_every_crew_bot_can_describe_itself(self):
        from mem20botz.crew import Crew
        for bot in Crew().bots:
            self.assertIn("reads:", bot.describe(), bot.nick)

class TestCli(unittest.TestCase):
    def _run(self, argv):
        from mem20botz.cli import main
        return main(argv)

    def test_version(self):
        self.assertEqual(self._run(["--version"]), 0)

    def test_no_command_is_help_and_exits_two(self):
        self.assertEqual(self._run([]), 2)

    def test_bots_lists_every_bot(self):
        self.assertEqual(self._run(["bots"]), 0)

    def test_whoami_works(self):
        self.assertEqual(self._run(["whoami"]), 0)

    def test_whoami_json(self):
        import json
        import io
        import contextlib
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            self.assertEqual(self._run(["whoami", "--json"]), 0)
        self.assertEqual(json.loads(buf.getvalue())["name"], "Jayson")

    def test_watch_against_nothing_exits_one(self):
        self.assertEqual(
            self._run(["watch", "--host", "127.0.0.1", "--port", "1",
                       "--seconds", "1"]), 1)


if __name__ == "__main__":
    unittest.main()

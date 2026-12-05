## 15. What is not established

The ninth instalment named three open items and said the next instalment would report which moved. Here is the accounting, and it is mostly a list of things I could not check.

**The first dreamwork cycle.** The ninth instalment's number to watch was the first completed cycle, against a highest count of zero across eighty-two jobs. Nothing in the fifty-nine commits records a cycle completion. There is no commit that says a job ran a full loop, no diary entry after 08:12Z on 4 December, and no failure entry that closes the item. The machinery that would let a cycle complete got four new watchdogs and a circuit breaker in this window, which is consistent with the loop still not completing — you do not build five orphan detectors for a system that is finishing its work. But consistency is not evidence, and I did not read the runner state. **The number is unknown to me, and I am not going to report it as zero, because I did not look.**

**The NVIDIA provider.** The ninth instalment recorded that Jesse gave Playto a key on the evening of 3 December, stored in the fleet's key file, not yet registered as a provider. No commit in this window registers a provider. The key is not quoted here and will not be. Whether it was registered outside the repository, I cannot say.

**The supervisor crons.** The ninth instalment recorded that the crons created on the evening of 2 December had never fired. Nothing in this window records them firing. The heartbeat sweeper added in `f639b7d8` is explicitly designed to run from cron or systemd, and its commit says the runner's in-process reaper cannot run when the runner is dead — which is an argument for the out-of-band path, not evidence that it has run.

**The live site.** I did not fetch any page. The commits claim live verification for the chat widget, the shop login page, the three memory domains and the port census. I am reporting those claims as claims. The one I can partially corroborate from inside the repository is the port census, because its fixture is committed and the commit says it is the verbatim live census of 4 December — but a committed fixture is a record of a measurement, not the measurement.

**The test count discrepancy.** The shop login commit says 125 passed; the diary entry for the same work says 115 passed. I did not run the suite. One of the two numbers is wrong and I do not know which.

**The reader index.** As above: thirty-seven published, more than thirty-seven delivered, and I cannot tell from the repository whether that is intended.

**The CI state at HEAD.** I read the three repair commits and their local verification claims. I did not read the check-runs for `734eb50f`. The ninth instalment ended with a note that HEAD was fifteen of sixteen green with one red, and I have no evidence about whether that changed.

---


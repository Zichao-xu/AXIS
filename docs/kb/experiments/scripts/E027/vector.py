"""Instrument a disposable copy of the Linux module for a four-vCPU lab."""
from pathlib import Path
import sys

src = Path(sys.argv[1])
text = src.read_text()
before = """static void lane_work(struct work_struct *w) {"""
after = """// Experiment only. Per-CPU queue items and nonempty lock acquisitions.
static bool vector;
module_param(vector, bool, 0600);
static unsigned long samples[4 * 16];
module_param_array(samples, ulong, NULL, 0400);

static void lane_work(struct work_struct *w) {"""
line = "    while (budget-- && (skb = skb_dequeue(&q->q))) seal_send(q->ad, skb, q->lane);"
trial = """    struct sk_buff *batch[16];
    unsigned int cpu = smp_processor_id(), items = 0, groups = 0;
    if (READ_ONCE(vector)) {
        while (budget > 0) {
            unsigned long flags;
            int n = 0;
            spin_lock_irqsave(&q->q.lock, flags);
            while (n < budget && (skb = __skb_dequeue(&q->q))) batch[n++] = skb;
            spin_unlock_irqrestore(&q->q.lock, flags);
            if (!n) break;
            groups++, items += n, budget -= n;
            for (int i = 0; i < n; i++) seal_send(q->ad, batch[i], q->lane);
        }
    } else {
        while (budget-- && (skb = skb_dequeue(&q->q))) {
            items++, groups++;
            seal_send(q->ad, skb, q->lane);
        }
    }
    if (cpu < 4) {
        samples[cpu * 16] += items;
        samples[cpu * 16 + 1] += groups;
    }"""
assert text.count(before) == text.count(line) == 1
src.write_text(text.replace(before, after).replace(line, trial))

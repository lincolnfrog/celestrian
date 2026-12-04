/**
 * A Playwright reporter that writes the run's totals and its failures
 * to the GitHub Actions job summary ($GITHUB_STEP_SUMMARY): the table at
 * the top of a CI run. A no-op anywhere that variable isn't set.
 */

import { appendFileSync } from 'node:fs';

export default class SummaryReporter {
    constructor({ title = 'Playwright' } = {}) {
        this.title = title;
        this.failed = [];
        this.flaky = [];
        this.counts = { passed: 0, failed: 0, flaky: 0, skipped: 0 };
    }

    onTestEnd(test, result) {
        // Retries: only the last result of a test counts.
        if (result.retry < test.retries && result.status !== 'passed'
            && result.status !== 'skipped') return;
        const outcome = test.outcome();
        const where = `${test.location.file.split(/[\\/]/).slice(-2).join('/')}:${test.location.line}`;
        const name = test.titlePath().filter(Boolean).slice(2).join(' › ');
        if (outcome === 'expected') {
            this.counts[result.status === 'skipped' ? 'skipped' : 'passed']++;
        } else if (outcome === 'skipped') {
            this.counts.skipped++;
        } else if (outcome === 'flaky') {
            this.counts.flaky++;
            this.flaky.push(`\`${where}\` ${name}`);
        } else {
            this.counts.failed++;
            // The message carries the terminal's colour codes: strip them.
            const first = (result.error?.message || '').split('\n')[0]
                // eslint-disable-next-line no-control-regex
                .replace(/\x1b\[[0-9;]*m/g, '').slice(0, 200);
            this.failed.push(`\`${where}\` ${name}${first ? ` — ${first}` : ''}`);
        }
    }

    onEnd(result) {
        const file = process.env.GITHUB_STEP_SUMMARY;
        if (!file) return;
        const c = this.counts;
        const icon = result.status === 'passed' ? '✅' : '❌';
        const secs = Math.round(result.duration / 1000);
        const lines = [
            `### ${icon} ${this.title}`,
            '',
            '| passed | failed | flaky | skipped | time |',
            '| ---: | ---: | ---: | ---: | ---: |',
            `| ${c.passed} | ${c.failed} | ${c.flaky} | ${c.skipped} | ${Math.floor(secs / 60)}m ${secs % 60}s |`,
            '',
        ];
        if (this.failed.length) {
            lines.push('**Failed**', '', ...this.failed.map(f => `- ${f}`), '');
        }
        if (this.flaky.length) {
            lines.push('**Flaky** (passed on a retry)', '', ...this.flaky.map(f => `- ${f}`), '');
        }
        if (this.failed.length || this.flaky.length) {
            lines.push('The HTML report with traces and screenshots is in this run\'s artifacts.', '');
        }
        appendFileSync(file, lines.join('\n') + '\n');
    }
}

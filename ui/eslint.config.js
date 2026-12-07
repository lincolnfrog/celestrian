/**
 * ESLint for the UI, the specs and the differential harness
 * (`npm run lint`, run by CI). Correctness rules only: style is left to
 * the code as it stands.
 */
import js from '@eslint/js';
import globals from 'globals';

export default [
    { ignores: ['node_modules/**', 'playwright-report/**', 'test-results/**'] },
    js.configs.recommended,
    {
        languageOptions: {
            ecmaVersion: 'latest',
            sourceType: 'module',
            // The UI runs in the browser; the tests, the specs and the
            // differential run under node. One shared set keeps it simple.
            globals: { ...globals.browser, ...globals.node },
        },
        linterOptions: { reportUnusedDisableDirectives: 'error' },
        rules: {
            // A leading underscore marks a name kept on purpose: a
            // positional parameter, a destructured slot being skipped.
            'no-unused-vars': ['error', {
                argsIgnorePattern: '^_',
                varsIgnorePattern: '^_',
                destructuredArrayIgnorePattern: '^_',
                ignoreRestSiblings: true,
                caughtErrors: 'none',
            }],
            'no-empty': ['error', { allowEmptyCatch: true }],
        },
    },
];

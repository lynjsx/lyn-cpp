// Every way somebody would write @Auth, @Permission, @RateLimit ... either counts or is an error: never a comment that
// looks like a guard and does nothing.   node tests/test_annotations.mjs
import { app, ask, check, done, run, same, serve, PORT } from './lib.mjs';

const H = '#include <lyn/lyn.hpp>\n';
const page = (name, above = '', { before = '', inside = '', after = '', markup = '' } = {}) =>
  `${H}${before}${above}lyn::Node ${name}() {\n    int n = 1;\n${inside}    return <p>SECRET {n}${markup}</p>;\n}\n${after}`;

// ---- these count ----
const counts = {
  'above the component': '// @Auth\n',
  'indented': '    // @Auth\n',
  'without a space': '//@Auth\n',
  'with a tab': '\t//\t@Auth\n',
  'three slashes': '/// @Auth\n',
  '/* one line */': '/* @Auth */\n',
  '/** over lines */': '/**\n * @Auth\n */\n',
  'with a role': '// @Auth("admin")\n',
  'space before the bracket': '// @Auth ("admin")\n',
  'two on one line': '// @Auth @RateLimit(100, 60)\n',
  'two with a comma': '// @Auth, @RateLimit(100, 60)\n',
  'empty lines after it': '// @Auth\n\n\n',
  'other comments after it': '// @Auth\n// The page for members\n//\n',
  'Windows line ends': '// @Auth\r\n',
  'permission': '// @Permission("pages.see")\n',
  'a word of documentation comments after it': '/**\n * @Auth("admin")\n * @brief The page of the staff\n */\n',
};

// ---- these are errors: the comment doesn't count there, or can't be read ----
const errors = {
  'after a word of documentation comments': { above: '/**\n * @brief The page of the staff\n * @Auth("admin")\n */\n' },
  'after two of them': { above: '/** @note For the staff @see Login @Permission("pages.see") */\n' },
  'lower case': { above: '// @auth\n' },
  'upper case': { above: '// @AUTH\n' },
  'misspelled': { above: '// @Atuh\n' },
  'misspelled permission': { above: '// @Permision("pages.see")\n' },
  '@Server': { above: '// @Server\n' },
  'another framework\'s name': { above: '// @Guard("admin")\n' },
  'a space after the @': { above: '// @ Auth\n' },
  'open bracket': { above: '// @Auth(\n' },
  'role without quotes': { above: '// @Auth(admin)\n' },
  'text after it': { above: '// @Auth only members\n' },
  'a full stop after it': { above: '// @Auth.\n' },
  'text before it': { above: '// Guard: @Auth\n' },
  'permission without a value': { above: '// @Permission\n' },
  'empty permission': { above: '// @Permission("")\n' },
  'rate limit with one number': { above: '// @RateLimit(5)\n' },
  'rate limit of nothing': { above: '// @RateLimit(0, 60)\n' },
  'twice': { above: '// @Auth("admin")\n// @Auth\n' },
  '# comment': { above: '# @Auth\n' },
  '-- comment': { above: '-- @Auth\n' },
  '<!-- comment -->': { above: '<!-- @Auth -->\n' },
  'no comment at all': { above: '@Auth\n' },
  '#[Auth]': { above: '#[Auth]\n' },
  '[[Auth]]': { above: '[[Auth]]\n' },
  'above a namespace': { before: '// @Auth\nnamespace a { }\n' },
  'above using': { before: '// @Auth\nusing namespace lyn;\n' },
  'after code on the same line': { inside: '    n = 2; // @Auth\n' },
  'in the body': { inside: '    // @Auth\n' },
  'in the body, as /* */': { inside: '    /* @Auth */\n' },
  'in the markup': { markup: '{/* @Auth */}' },
  'in the markup, as HTML': { markup: '<!-- @Auth -->' },
  'at the end of the file': { after: '// @Auth\n' },
  'above an #include': { before: '// @Auth\n#include <stdio.h>\n' },
  'above a variable': { before: '// @Auth\nstatic int count = 0;\n', inside: '    n = count;\n' },
  'above a struct': { before: '// @Auth\nstruct point { int x; };\n' },
  'on the line of the signature': { after: 'lyn::Node Other() { // @Auth\n    return <p>x</p>;\n}\n' },
  'for something else': { above: '// @Job("x")\n' },
  'unknown renderer': { above: '// @Admin(renderer="tabel")\n' },
};

const files = { 'ui/start.lyncpp': `${H}// @Init\nvoid start() { lyn::Perms::defineRole("staff", "Staff"); lyn::Perms::grantRole("staff", "pages.see"); }\n` };
Object.values(counts).forEach((above, i) => { files[`ui/pages/ok${i}.lyncpp`] = page(`Case${i}`, above); });
files['ui/pages/bom.lyncpp'] = `\uFEFF// @Auth\n${page('Bom').replace(H, '')}`;
const dir = app('annotations-ok', files);
const ok = await run(['check', dir]);
check(ok.code === 0, 'the annotations that count compile', ok.out);
if (ok.code === 0) {
  const s = await serve(dir, PORT);
  try {
    for (const [i, what] of [...Object.keys(counts), 'a byte order mark'].entries()) {
      const r = await ask(s, i < Object.keys(counts).length ? `/ok${i}` : '/bom');
      check([302, 303, 401, 403].includes(r.status) && !r.text.includes('SECRET'), `counts: ${what}`, `${r.status} ${r.text.slice(0, 80)}`);
    }
  } finally { await s.stop(); }
}

const bad = {};
Object.values(errors).forEach((c, i) => { bad[`ui/pages/bad${i}.lyncpp`] = page(`Case${i}`, c.above || '', c).replace('Other', `Other${i}`); });
const r = await run(['check', app('annotations-bad', bad)]);
check(r.code !== 0, 'check refuses them');
Object.keys(errors).forEach((what, i) => {
  const line = r.out.split('\n').find(l => l.includes(`/bad${i}.lyncpp:`));
  check(!!line, `an error: ${what}`);
  if (process.env.SHOW) console.log(`  ${what.padEnd(34)} ${(line || '').replace(/^.*\.lyncpp:/, '')}`);
});

// ---- functions and endpoints, and where an annotation has no meaning ----
const single = async (what, text, want) => {
  const c = await run(['check', app('annotations-one', { 'ui/pages/index.lyncpp': page('Index'), 'ui/one.lyncpp': H + text })]);
  check(want ? want.test(c.out) && c.code !== 0 : c.code === 0, what, c.out);
};
const fn = above => `${above}int load_it() { return 1; }\n`;
await single('@Server on a function is an error that says what to write', fn('// @Server\n'), /one\.lyncpp:2: .*@Server.*@Public/);
await single('@Public on a function counts', fn('// @Public\n'), null);
{
  const c = await run(['check', app('annotations-one', { 'ui/pages/index.lyncpp': page('Index'), 'ui/one.lyncpp': `${H}// @Scheduled("61 * * * *")\nvoid tidy() { }\n` })]);
  same([c.code, /ui\/one\.lyncpp:2: @Scheduled\("61 \* \* \* \*"\) isn't a time: .*tidy doesn't run/.test(c.out)], [0, true], 'an unknown @Scheduled time is said, and stops nothing', c.out);
}
await single('a component annotation on a function is an error', fn('// @Route("/x")\n'), /one\.lyncpp:2: @Route/);
await single('a guard above a static function is an error: nothing would ask for it', '// @Auth\nstatic int twice(int n) { return n * 2; }\n// @Public\nint f() { return twice(1); }\n', /one\.lyncpp:3: .*static/);
await single('a guard above a prototype is an error', '// @Auth\nint later();\nint later() { return 1; }\n', /one\.lyncpp:2: /);
await single('an @ in prose and an e-mail address are fine', fn('// Ask anna@example.com, or @anna in the chat\n'), null);

same(Object.keys(errors).length > 30, true, 'all cases ran');
done('Annotations');

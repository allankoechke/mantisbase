import assert from 'node:assert/strict';
import test from 'node:test';
import { dtsPages } from '../scripts/lib/dts.mjs';
import { openapiPages } from '../scripts/lib/openapi.mjs';

test('generates one REST page per tag', () => {
  const spec = `
openapi: 3.1.0
servers: [{ url: http://localhost:7070/api/v1 }]
paths:
  /things:
    post:
      tags: [Things]
      summary: Create a thing
      requestBody:
        required: true
        content:
          application/json:
            schema: { $ref: '#/components/schemas/Thing' }
      responses:
        '201': { description: Created }
components:
  schemas:
    Thing:
      type: object
      required: [name]
      properties:
        name: { type: string, example: box }
`;
  const pages = openapiPages(spec, { base: '/v1/' });
  assert.deepEqual(pages.map((p) => p.slug), ['reference/rest', 'reference/rest/things', 'reference/rest/models']);
  assert.match(pages[1].body, /curl -X POST "http:\/\/localhost:7070\/api\/v1\/things"/);
  assert.match(pages[1].body, /\{"name":"box"\}/);
  assert.match(pages[0].body, /\/v1\/reference\/rest\/things\/#create-a-thing/);
});

test('generates JavaScript reference pages', () => {
  const pages = dtsPages('/** The app. */\ninterface App {\n  /** Close <now>. */\n  close(): void;\n}\ndeclare const app: App;\n');
  assert.equal(pages[1].slug, 'reference/js/app');
  assert.match(pages[1].body, /## close/);
  assert.match(pages[1].body, /&lt;now>/);
  assert.match(pages[0].body, /\[App\]\(\/reference\/js\/app\/\)/);
});

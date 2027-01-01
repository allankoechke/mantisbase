import fs from 'node:fs';
import { defineConfig } from 'astro/config';
import starlight from '@astrojs/starlight';
import config from './site.config.mjs';

const manifestFile = new URL('./src/generated/manifest.json', import.meta.url);
if (!fs.existsSync(manifestFile)) throw new Error('Run "npm run dev" or "npm run build" to prepare the docs first.');
const manifest = JSON.parse(fs.readFileSync(manifestFile, 'utf8'));

export default defineConfig({
  site: config.siteUrl,
  base: manifest.base,
  trailingSlash: 'always',
  devToolbar: { enabled: false },
  integrations: [
    starlight({
      title: config.title,
      description: config.description,
      logo: { src: './brand/logo-nbg.svg', alt: '' },
      favicon: '/favicon.svg',
      social: [
        { icon: 'github', label: 'GitHub', href: config.links.github },
        { icon: 'discord', label: 'Discord', href: config.links.discord },
      ],
      customCss: ['./src/styles/theme.css'],
      components: {
        SiteTitle: './src/components/SiteTitle.astro',
        SocialIcons: './src/components/TopNav.astro',
        MobileMenuFooter: './src/components/MobileMenuFooter.astro',
        Banner: './src/components/Banner.astro',
        MarkdownContent: './src/components/MarkdownContent.astro',
      },
      expressiveCode: { themes: ['github-dark-default', 'github-light-default'], styleOverrides: { borderRadius: '0.6rem' } },
      tableOfContents: { minHeadingLevel: 2, maxHeadingLevel: 3 },
      sidebar: manifest.sidebar,
      disable404Route: manifest.base !== '/',
    }),
  ],
});

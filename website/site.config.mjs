// Settings for the MantisBase documentation site.
export default {
  title: 'MantisBase',
  description: 'Guides and API reference for MantisBase, an open-source backend in a single binary.',
  siteUrl: 'https://docs.mantisbase.com',
  repo: 'allankoechke/mantisbase',
  versions: {
    // How many stable releases to publish besides the latest one.
    older: Number(process.env.MB_DOCS_OLDER_VERSIONS || 2),
    // Publish the newest alpha, beta, or rc when it is newer than the latest stable release.
    prerelease: true,
    // Address of the latest stable release.
    alias: 'latest',
  },
  links: {
    home: 'https://mantisbase.com',
    demo: 'https://demo.mantisbase.com',
    github: 'https://github.com/allankoechke/mantisbase',
    discord: 'https://discord.gg/9437XTKRvN',
  },
};

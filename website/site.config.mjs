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
  // HTTP client SDKs. `id` is the address under /sdk/.
  sdks: [
    { id: 'javascript', name: 'JavaScript', repo: 'koaleygroup/mantisbase-sdk-js', branch: 'master' },
    { id: 'python', name: 'Python', repo: 'koaleygroup/mantisbase-sdk-python', branch: 'master' },
    { id: 'go', name: 'Go', repo: 'koaleygroup/mantisbase-sdk-go', branch: 'master' },
    { id: 'cpp', name: 'C++', repo: 'koaleygroup/mantisbase-sdk-cpp', branch: 'master' },
  ],
  links: {
    home: 'https://mantisbase.com',
    demo: 'https://demo.mantisbase.com',
    github: 'https://github.com/allankoechke/mantisbase',
    discord: 'https://discord.gg/9437XTKRvN',
  },
};

"""Add optional asset-pack and TV configuration to the generated Gradle template."""
import copy
import sys
from pathlib import Path
from zipfile import ZipFile

SETTINGS = """
// Purr writes only data. Never evaluate game-supplied Gradle source.
def configFile = file('purr-export.json')
def config = configFile.exists() ? new groovy.json.JsonSlurper().parse(configFile) : [:]
(config.packs ?: []).each { pack ->
    if (!(pack.name ==~ /[a-z][a-z0-9_]{0,49}/) ||
            !(pack.mode in ['install-time', 'fast-follow', 'on-demand'])) {
        throw new GradleException('Invalid asset pack name or delivery mode')
    }
    def path = ':purr_' + pack.name
    def directory = file('purr_' + pack.name)
    directory.mkdirs()
    def source = file(pack.source)
    if (!source.isFile() || !source.name.endsWith('.pck') || !source.length()) {
        throw new GradleException("Missing or empty asset pack: " + pack.name)
    }
    def target = new File(directory, 'src/main/assets')
    def formats = ['astc', 'etc2', 's3tc']
    def variants = pack.textures ?: [:]
    if (!formats.containsAll(variants.keySet())) {
        throw new GradleException('Unsupported texture compression format')
    }
    // Remove only previously staged files when switching presets or removing a variant.
    def stage = { folder, input ->
        def output = new File(folder, pack.name + '.pck')
        if (input == null) {
            java.nio.file.Files.deleteIfExists(output.toPath())
        } else {
            folder.mkdirs()
            java.nio.file.Files.copy(input.toPath(), output.toPath(),
                    java.nio.file.StandardCopyOption.REPLACE_EXISTING)
        }
    }
    stage(target, variants ? null : source)
    stage(new File(target, 'textures'), variants ? source : null)
    formats.each { format ->
        stage(new File(target, 'textures#tcf_' + format), variants[format] ? file(variants[format]) : null)
    }
    include path
    project(path).projectDir = directory
    project(path).buildFileName = '../purr-pack.gradle'
}
"""

PACK = """
plugins {
    id 'com.android.asset-pack'
}

def config = new groovy.json.JsonSlurper().parse(rootProject.file('purr-export.json'))
def pack = config.packs.find { project.name == 'purr_' + it.name }
assetPack {
    packName = pack.name
    dynamicDelivery {
        deliveryType = pack.mode
    }
}
"""

APP = """
def purrConfigFile = file('purr-export.json')
// Check again if an archive disappears between editor validation and Gradle.
if (project.hasProperty('plugins_local_binaries')) {
    if (!purrConfigFile.isFile()) {
        throw new GradleException('Missing Purr export configuration')
    }
    getGodotPluginsLocalBinaries().each { path ->
        def archive = file(path)
        if (archive.name.startsWith('purr_') && archive.name.endsWith('.aar') && !archive.isFile()) {
            throw new GradleException('Missing Purr Android plugin: ' + archive.name)
        }
    }
}
if (purrConfigFile.exists()) {
    def config = new groovy.json.JsonSlurper().parse(purrConfigFile)
    if (config.eos_scheme) {
        // The EOS SDK AAR requires desugaring and references this string from its manifest.
        android.compileOptions.coreLibraryDesugaringEnabled = true
        dependencies.add('coreLibraryDesugaring', 'com.android.tools:desugar_jdk_libs:2.0.3')
        android.defaultConfig.resValue('string', 'eos_login_protocol_scheme', config.eos_scheme)
    }
    if (config.packs) {
        if (config.packs.any { it.textures }) {
            android.bundle.texture.enableSplit = true
        }
        android.assetPacks = [':assetPackInstallTime'] + config.packs.collect { ':purr_' + it.name }
    }
    if (config.banner) {
        def drawable = file('purr-tv/res/drawable-xhdpi')
        drawable.mkdirs()
        java.nio.file.Files.copy(file(config.banner).toPath(), new File(drawable, 'purr_banner.png').toPath(),
                java.nio.file.StandardCopyOption.REPLACE_EXISTING)
        android.sourceSets.main.res.srcDir('purr-tv/res')
        android.sourceSets.main.manifest.srcFile('purr-tv/AndroidManifest.xml')
    }
}
"""


def package(path):
    tmp = path.with_suffix('.purr.zip')
    with ZipFile(path) as source, ZipFile(tmp, 'w') as target:
        if 'purr-pack.gradle' in source.namelist():
            raise ValueError('Expected a fresh Android source template')
        for entry in source.infolist():
            data = source.read(entry)
            if entry.filename == 'settings.gradle':
                data += SETTINGS.encode()
            if entry.filename == 'build.gradle':
                data += APP.encode()
            target.writestr(copy.copy(entry), data)
        manifest = source.read('src/main/AndroidManifest.xml')
        target.writestr('purr-tv/AndroidManifest.xml', manifest.replace(
            b'<application', b'<application android:banner="@drawable/purr_banner"', 1))
        target.writestr('purr-pack.gradle', PACK)
    tmp.replace(path)


if __name__ == '__main__':
    package(Path(sys.argv[1]))

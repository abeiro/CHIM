<?php

/**
 * Content-only plugin drafts the assistant builds through /api/v1/plugins/drafts (API 2.1).
 *
 * A draft is a plugin folder in the plugin store's "drafts" folder (<store>/drafts/<id>/). Only plugin.json and
 * JSON or Markdown files under assets/ can be written, so a draft never holds PHP: it ships "content" (lore, bios,
 * world rules, data-only actions, NPC scripts and triggers) and nothing else. check() reads it with ManifestReader, so every content kind and
 * rule the reader knows applies here too. enable() runs it in place, like a dev link, with source "studio"; export()
 * packs it as a mod-manager ZIP with CHIM/Plugins/<id>/ at its root, like build.ps1 -Zip.
 */
declare(strict_types=1);

namespace Chim\Managers\PluginManager;

use Chim\Core\Entities\System\Plugin;
use InvalidArgumentException;
use JsonException;
use RecursiveDirectoryIterator;
use RecursiveIteratorIterator;
use FilesystemIterator;
use RuntimeException;
use ZipArchive;

final class PluginDrafts
{
    public const FOLDER = 'drafts';
    // The files a draft may hold: the manifest, and JSON or Markdown files under assets/.
    private const PATH_PATTERN = '#\A(?:plugin\.json|assets/(?:[A-Za-z0-9_-]+/)*[A-Za-z0-9_-][A-Za-z0-9_.-]*\.(?:json|md))\z#';
    private const ID_PATTERN = '/\A[a-z][a-z0-9]*(?:-[a-z0-9]+)*\z/';
    private const MAX_FILES = 64;
    // Manifest fields that need PHP, which a draft cannot ship.
    private const CODE_FIELDS = ['entry', 'autoload', 'hooks', 'actions', 'workers'];

    public function __construct(
        private readonly PluginManager $manager,
        private readonly ManifestReader $reader = new ManifestReader(),
    ) {
    }

    /**
     * Lists every draft with its name and, once enabled, its state.
     *
     * @return list<array<string, mixed>>
     */
    public function all(): array
    {
        $drafts = [];
        foreach (glob($this->root() . '/*', GLOB_ONLYDIR) ?: [] as $folder) {
            $id = basename($folder);
            if (preg_match(self::ID_PATTERN, $id) === 1) {
                $drafts[] = $this->describe($id);
            }
        }

        return $drafts;
    }

    /**
     * Describes one draft: id, name, files, whether it is installed as a studio plugin, and its state.
     *
     * @return array<string, mixed>
     */
    public function describe(string $id): array
    {
        $folder = $this->folder($id);
        $manifest = json_decode((string) @file_get_contents($folder . '/' . ManifestReader::FILE_NAME), true);
        $row = Plugin::find($id);
        $installed = $row !== null && $row->getSource() === PluginManager::SOURCE_STUDIO;

        return [
            'id' => $id,
            'name' => is_array($manifest) && is_string($manifest['name'] ?? null) ? $manifest['name'] : $id,
            'files' => $this->files($folder),
            'state' => $installed ? $row->getState() : 'draft',
            'last_error' => $installed ? $row->getLastError() : null,
        ];
    }

    /**
     * Creates a draft with a minimal content-only plugin.json.
     *
     * @throws InvalidArgumentException When the id is not a plugin id, or a draft or installed plugin already uses it.
     */
    public function create(string $id, string $name, string $description): array
    {
        if (preg_match(self::ID_PATTERN, $id) !== 1 || strlen($id) > 64 || $id === self::FOLDER) {
            throw new InvalidArgumentException('"id" must be lowercase words joined by hyphens, such as "guard-remarks".');
        }
        $name = trim($name);
        if ($name === '' || mb_strlen($name) > 100 || mb_strlen($description) > 500) {
            throw new InvalidArgumentException('"name" (1-100 characters) is required; "description" is at most 500 characters.');
        }
        $folder = $this->root() . '/' . $id;
        if (is_dir($folder)) {
            throw new InvalidArgumentException("A draft '{$id}' already exists.");
        }
        $row = Plugin::find($id);
        if ($row !== null) {
            throw new InvalidArgumentException("An installed plugin already uses the id '{$id}'; pick another.");
        }
        if (!@mkdir($folder . '/assets', 0775, true) && !is_dir($folder . '/assets')) {
            throw new RuntimeException('Cannot write to the plugin store ' . $this->root() . '.');
        }
        $manifest = [
            '$schema' => PluginScaffold::SCHEMA_URL,
            'id' => $id,
            'name' => $name,
            'version' => '0.1.0',
            'description' => $description,
            'api' => PluginScaffold::apiRange(),
            'content' => new \stdClass(),
        ];
        $this->write($folder . '/' . ManifestReader::FILE_NAME, (string) json_encode($manifest, JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE) . "\n");

        return $this->describe($id);
    }

    /**
     * Writes one file of a draft and returns the draft with its check; an enabled draft that checks out is applied at once.
     *
     * @return array<string, mixed>
     * @throws InvalidArgumentException When the path is not allowed, the content is too large or a JSON file does not parse.
     */
    public function put(string $id, string $path, string $content): array
    {
        $folder = $this->folder($id);
        if (preg_match(self::PATH_PATTERN, $path) !== 1 || str_contains($path, '..')) {
            throw new InvalidArgumentException('"path" must be plugin.json or a .json or .md file under assets/, such as assets/lore.json.');
        }
        if (strlen($content) > ManifestReader::MAX_CONTENT_BYTES) {
            throw new InvalidArgumentException('"content" is larger than 2 MiB.');
        }
        if (str_ends_with($path, '.json')) {
            try {
                json_decode($content, true, 64, JSON_THROW_ON_ERROR);
            } catch (JsonException $exception) {
                throw new InvalidArgumentException("{$path} is not valid JSON: {$exception->getMessage()}");
            }
        }
        if (!is_file($folder . '/' . $path) && count($this->files($folder)) >= self::MAX_FILES) {
            throw new InvalidArgumentException('A draft holds at most ' . self::MAX_FILES . ' files.');
        }
        $directory = dirname($folder . '/' . $path);
        if (!is_dir($directory) && !@mkdir($directory, 0775, true) && !is_dir($directory)) {
            throw new RuntimeException("Cannot create {$path}.");
        }
        $this->write($folder . '/' . $path, $content);

        $problems = $this->problems($id);
        $row = Plugin::find($id);
        if ($problems === [] && $row !== null && $row->getSource() === PluginManager::SOURCE_STUDIO
            && $row->getState() === PluginState::Enabled->value) {
            // Content is read when the plugin is linked, so an enabled draft is linked again to use the new file.
            $this->manager->link($folder, PluginManager::SOURCE_STUDIO);
        }

        return ['written' => $path, 'problems' => $problems, 'draft' => $this->describe($id)];
    }

    /**
     * Returns every problem of a draft: the manifest reader's (manifest and each content file), and fields that need PHP.
     *
     * @return list<string>
     */
    public function problems(string $id): array
    {
        $folder = $this->folder($id);
        $problems = [];
        try {
            $this->reader->read($folder, $id);
        } catch (InvalidManifestException $exception) {
            $problems = $exception->problems;
        }
        $data = json_decode((string) @file_get_contents($folder . '/' . ManifestReader::FILE_NAME), true);
        foreach (is_array($data) ? array_intersect(self::CODE_FIELDS, array_keys($data)) : [] as $field) {
            $problems[] = "\"{$field}\" needs PHP; a draft is content-only, so remove it.";
        }

        return array_values($problems);
    }

    /**
     * Runs a draft in place (source "studio"), switched on, and returns the draft.
     *
     * @return array<string, mixed>
     * @throws InvalidArgumentException When the draft has problems, another plugin uses the id, or linking fails.
     */
    public function enable(string $id): array
    {
        $folder = $this->folder($id);
        $problems = $this->problems($id);
        if ($problems !== []) {
            throw new InvalidArgumentException('Fix the draft first: ' . implode(' ', $problems));
        }
        $row = Plugin::find($id);
        if ($row !== null && $row->getSource() !== PluginManager::SOURCE_STUDIO) {
            throw new InvalidArgumentException("An installed plugin already uses the id '{$id}' (source {$row->getSource()}).");
        }
        $this->manager->link($folder, PluginManager::SOURCE_STUDIO);
        // Linking keeps the user's earlier "off"; enabling a draft is that user's "on".
        if (Plugin::find($id)?->getState() !== PluginState::Enabled->value) {
            $this->manager->enable($id);
        }

        return $this->describe($id);
    }

    /**
     * Switches an enabled draft off; it stays installed, so enable() switches it on again.
     *
     * @return array<string, mixed>
     */
    public function disable(string $id): array
    {
        $this->folder($id);
        $row = Plugin::find($id);
        if ($row !== null && $row->getSource() === PluginManager::SOURCE_STUDIO && $row->getState() === PluginState::Enabled->value) {
            $this->manager->disable($id);
        }

        return $this->describe($id);
    }

    /**
     * Packs a draft that checks out into a ZIP file for a mod manager (CHIM/Plugins/<id>/... at its root) and returns its path.
     *
     * The caller sends and deletes the file.
     *
     * @throws InvalidArgumentException When the draft has problems.
     */
    public function export(string $id): string
    {
        $folder = $this->folder($id);
        $problems = $this->problems($id);
        if ($problems !== []) {
            throw new InvalidArgumentException('Fix the draft first: ' . implode(' ', $problems));
        }
        if (!class_exists(ZipArchive::class)) {
            throw new RuntimeException('This PHP has no zip extension.');
        }
        $file = (string) tempnam(sys_get_temp_dir(), 'chim-draft-');
        $zip = new ZipArchive();
        if ($zip->open($file, ZipArchive::OVERWRITE) !== true) {
            throw new RuntimeException('Cannot create the ZIP file.');
        }
        foreach ($this->files($folder) as $path) {
            $zip->addFile($folder . '/' . $path, "CHIM/Plugins/{$id}/{$path}");
        }
        $zip->close();

        return $file;
    }

    /**
     * Deletes a draft: uninstalls its studio plugin (its data is kept) and removes the folder.
     */
    public function delete(string $id): void
    {
        $folder = $this->folder($id);
        $row = Plugin::find($id);
        if ($row !== null && $row->getSource() === PluginManager::SOURCE_STUDIO) {
            if ($row->getState() === PluginState::Enabled->value) {
                $this->manager->disable($id);
            }
            $this->manager->uninstall($id, false);
        }
        PluginManager::removeTree($folder);
    }

    /**
     * Returns the folder that holds every draft.
     */
    private function root(): string
    {
        return $this->manager->storeDirectory() . '/' . self::FOLDER;
    }

    /**
     * Returns an existing draft's folder.
     *
     * @throws InvalidArgumentException When there is no such draft ("Unknown plugin draft", answered as 404).
     */
    private function folder(string $id): string
    {
        $folder = $this->root() . '/' . $id;
        if (preg_match(self::ID_PATTERN, $id) !== 1 || !is_dir($folder)) {
            throw new InvalidArgumentException("Unknown plugin draft '{$id}'.");
        }

        return $folder;
    }

    /**
     * Lists a draft's files, relative to its folder, sorted.
     *
     * @return list<string>
     */
    private function files(string $folder): array
    {
        $files = [];
        $root = rtrim(str_replace('\\', '/', $folder), '/');
        foreach (new RecursiveIteratorIterator(new RecursiveDirectoryIterator($root, FilesystemIterator::SKIP_DOTS)) as $file) {
            if ($file->isFile()) {
                $files[] = substr(str_replace('\\', '/', $file->getPathname()), strlen($root) + 1);
            }
        }
        sort($files, SORT_STRING);

        return $files;
    }

    /**
     * Writes a file whole, through a temporary file, so a reader never sees half of it.
     */
    private function write(string $file, string $content): void
    {
        $temporary = $file . '.tmp-' . bin2hex(random_bytes(4));
        if (@file_put_contents($temporary, $content) !== strlen($content) || !@rename($temporary, $file)) {
            @unlink($temporary);
            throw new RuntimeException('Cannot write ' . basename($file) . ' in the plugin store.');
        }
    }
}

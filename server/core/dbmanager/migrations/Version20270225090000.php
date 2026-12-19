<?php

/**
 * Keeps plugin SQL off the Oghma rows a plugin's "content.lore" made.
 *
 * Version20270224090000 let plugin SQL (role chim_plugins) change and delete every core_oghma_custom row with its own
 * plugin_id. That includes the rows its "content.lore" file made (provenance {"plugin": <id>}), which the next lore
 * sync silently writes back. The core_oghma_custom_plugin_own policy now leaves those rows out, so plugin SQL changes
 * only the rows it or core()->oghma() wrote; the lore file stays the one place to change the others.
 *
 * Running it again changes nothing. down() puts back the policy of Version20270224090000.
 */
declare(strict_types=1);

namespace Chim\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20270225090000 extends AbstractMigration
{
    // A row a plugin's "content.lore" made, as OghmaCustom::pluginOf() tells it; never NULL, so NOT works on it.
    private const LORE_ROW = "COALESCE(source = 'import' AND jsonb_typeof(provenance -> 'plugin') = 'string', false)";

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return "Keep plugin SQL off the Oghma rows of the plugin's content.lore";
    }

    /**
     * Makes the plugin policy leave out the rows a "content.lore" file made.
     */
    public function up(Schema $schema): void
    {
        $this->replacePolicy(' AND NOT ' . self::LORE_ROW);
    }

    /**
     * Puts back the policy without that condition.
     */
    public function down(Schema $schema): void
    {
        $this->replacePolicy('');
    }

    /**
     * Creates core_oghma_custom_plugin_own again with an extra condition on the rows it reads, changes and deletes.
     */
    private function replacePolicy(string $extra): void
    {
        $own = "current_user = 'chim_plugins' AND plugin_id = NULLIF(current_setting('chim.plugin_id', true), '')";
        $this->addSql('DROP POLICY IF EXISTS core_oghma_custom_plugin_own ON core_oghma_custom');
        $this->addSql(
            'CREATE POLICY core_oghma_custom_plugin_own ON core_oghma_custom '
            . "USING ({$own}{$extra}) "
            . "WITH CHECK ({$own}{$extra} "
            . "AND source = 'import' AND kind = CASE WHEN EXISTS (SELECT 1 FROM core_oghma_article a "
            . "WHERE a.topic = core_oghma_custom.topic) THEN 'addition' ELSE 'custom_only' END)"
        );
    }
}

<?php

/**
 * Moves OpenRouter vision and chat connectors off google/gemini-2.5-flash, which OpenRouter no longer serves.
 *
 * Every request to that model answers 404, so Soulgaze, manual captures and background vision all fail.
 * The fresh-install seed stored it as the default vision connector and as chat catalog row
 * "openrouter gemini-2.5-flash-lite". Rows that still name it on an OpenRouter URL get
 * google/gemini-3.5-flash-lite, the model old CHIM falls back to for the same retired id. (Plain
 * gemini-3.5-flash reasons first and spends a short vision reply budget before it writes any text.)
 * The seeded labels follow the model; a label the user changed is kept. Other models, drivers and URLs
 * are not touched. Running it again changes nothing.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261203090000 extends AbstractMigration
{
    private const RETIRED = 'google/gemini-2.5-flash';
    private const REPLACEMENT = 'google/gemini-3.5-flash-lite';

    /**
     * Describes the migration in the status list.
     */
    public function getDescription(): string
    {
        return 'Move vision and chat connectors off the retired Gemini 2.5 Flash model';
    }

    /**
     * Points the retired model's OpenRouter vision rows at the replacement.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'UPDATE public.core_itt_connector SET '
            . "metadata = jsonb_set(metadata, '{model}', to_jsonb('" . self::REPLACEMENT . "'::text)), "
            . "label = CASE WHEN label = 'Gemini 2.5 Flash' THEN 'Gemini 3.5 Flash Lite' ELSE label END "
            . "WHERE driver = 'openrouter' AND url LIKE 'https://openrouter.ai/%' "
            . "AND metadata ->> 'model' = '" . self::RETIRED . "'"
        );
        $this->addSql(
            "UPDATE public.core_llm_connector SET model = '" . self::REPLACEMENT . "', "
            . "label = CASE WHEN label = 'openrouter gemini-2.5-flash-lite' THEN '" . self::REPLACEMENT . "' ELSE label END "
            . "WHERE url LIKE 'https://openrouter.ai/%' AND model = '" . self::RETIRED . "'"
        );
    }

    /**
     * Leaves the rows as they are: the retired model cannot answer, so restoring it would only break vision again.
     */
    public function down(Schema $schema): void
    {
    }
}

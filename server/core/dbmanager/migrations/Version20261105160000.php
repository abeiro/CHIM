<?php

/**
 * Adds the timeline control row and the receipts of save and load operations.
 *
 * core_timeline_control holds exactly one row, created here and never by the
 * application: its lock orders every save and load, and its counters tell a
 * client which load the server currently follows. A missing row means this
 * migration did not run; the server then refuses saves and loads instead of
 * starting again from zero. core_save_operation keeps one compact receipt for
 * each accepted save or load, so a retried request gets its original answer
 * instead of running twice. Receipts are never pruned automatically, and
 * down() refuses to run for the same reason.
 */
declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

final class Version20261105160000 extends AbstractMigration
{
    /**
     * Creates both tables and seeds the single control row.
     */
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_timeline_control ('
            . 'control_id SMALLINT NOT NULL, '
            . 'control_revision BIGINT NOT NULL DEFAULT 0, '
            . 'load_generation BIGINT NOT NULL DEFAULT 0, '
            . 'current_client_load_id UUID DEFAULT NULL, '
            . 'last_order_gamets BIGINT DEFAULT NULL, '
            . 'guarded_mode BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'updated_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (control_id), '
            . 'CONSTRAINT core_timeline_control_single_row CHECK (control_id = 1)'
            . ')'
        );
        $this->addSql('INSERT INTO public.core_timeline_control (control_id) VALUES (1)');

        $this->addSql(
            'CREATE TABLE public.core_save_operation ('
            . 'operation_id UUID NOT NULL, '
            . 'operation_type TEXT NOT NULL, '
            . 'request_hash TEXT NOT NULL, '
            . 'playthrough_id UUID NOT NULL, '
            . 'gamets BIGINT NOT NULL, '
            . 'client_load_id UUID NOT NULL, '
            . 'starts_load BOOLEAN NOT NULL DEFAULT FALSE, '
            . 'expected_control_revision BIGINT NOT NULL, '
            . 'accepted_control_revision BIGINT NOT NULL, '
            . 'load_generation BIGINT NOT NULL, '
            . 'response JSONB NOT NULL, '
            . 'created_at TIMESTAMP WITHOUT TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'PRIMARY KEY (operation_id)'
            . ')'
        );
    }

    /**
     * Refuses to run: dropping the receipts and counters would let an old
     * operation be accepted again after a later upgrade.
     */
    public function down(Schema $schema): void
    {
        $this->throwIrreversibleMigrationException(
            'Version20261105160000 cannot be reverted: dropping core_save_operation and core_timeline_control '
            . 'would let already accepted saves and loads run again.'
        );
    }
}

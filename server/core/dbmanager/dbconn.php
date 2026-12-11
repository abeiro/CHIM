<?php

/**
 * Provides the shared PostgreSQL connection and common query operations.
 */
declare(strict_types=1);

class DbConn
{
    private PDO $connection;

    /**
     * Opens a PostgreSQL connection using the supplied configuration.
     *
     * @param array{host: string, port: int|string, database: string, username: string, password: string} $config
     */
    public function __construct(array $config)
    {
        foreach (['host', 'port', 'database', 'username', 'password'] as $key) {
            if (!array_key_exists($key, $config)) {
                throw new InvalidArgumentException("Database configuration is missing '{$key}'.");
            }
        }

        $dsn = sprintf(
            'pgsql:host=%s;port=%s;dbname=%s;sslmode=disable',
            $config['host'],
            $config['port'],
            $config['database']
        );

        $this->connection = new PDO($dsn, $config['username'], $config['password'], [
            PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,
            PDO::ATTR_EMULATE_PREPARES => false,
        ]);
    }

    /**
     * Fetches one result row or null when the query returns no rows.
     *
     * @param array<string, mixed> $params
     * @return array<string, mixed>|null
     */
    public function fetch(string $query, array $params = []): ?array
    {
        $statement = $this->execute($query, $params);
        $row = $statement->fetch(PDO::FETCH_ASSOC);

        return $row === false ? null : $row;
    }

    /**
     * Fetches all result rows returned by a query.
     *
     * @param array<string, mixed> $params
     * @return array<int, array<string, mixed>>
     */
    public function fetchAll(string $query, array $params = []): array
    {
        return $this->execute($query, $params)->fetchAll(PDO::FETCH_ASSOC);
    }

    /**
     * Inserts one row and returns the number of affected rows.
     *
     * @param array<string, mixed> $data
     */
    public function insert(string $table, array $data): int
    {
        if ($data === []) {
            throw new InvalidArgumentException('Insert data cannot be empty.');
        }

        $columns = array_keys($data);
        $quotedColumns = array_map(fn (string $column): string => $this->quoteIdentifier($column), $columns);
        $placeholders = array_map(fn (string $column): string => ':insert_' . $column, $columns);
        $params = [];
        foreach ($data as $column => $value) {
            $params['insert_' . $column] = $value;
        }

        $query = sprintf(
            'INSERT INTO %s (%s) VALUES (%s)',
            $this->quoteIdentifier($table),
            implode(', ', $quotedColumns),
            implode(', ', $placeholders)
        );

        return $this->execute($query, $params)->rowCount();
    }

    /**
     * Updates rows matching the supplied condition.
     *
     * @param array<string, mixed> $data
     * @param array<string, mixed> $whereParams
     */
    public function update(string $table, array $data, string $where, array $whereParams = []): int
    {
        if ($data === [] || trim($where) === '') {
            throw new InvalidArgumentException('Update data and conditions cannot be empty.');
        }

        $assignments = [];
        $params = $whereParams;
        foreach ($data as $column => $value) {
            $parameter = 'update_' . $column;
            $assignments[] = $this->quoteIdentifier($column) . ' = :' . $parameter;
            $params[$parameter] = $value;
        }

        $query = sprintf(
            'UPDATE %s SET %s WHERE %s',
            $this->quoteIdentifier($table),
            implode(', ', $assignments),
            $where
        );

        return $this->execute($query, $params)->rowCount();
    }

    /**
     * Inserts a row or updates it when a conflict occurs on the given columns.
     *
     * @param array<string, mixed> $data
     * @param array<int, string> $conflictColumns
     */
    public function upsert(string $table, array $data, array $conflictColumns): int
    {
        if ($data === [] || $conflictColumns === []) {
            throw new InvalidArgumentException('Upsert data and conflict columns cannot be empty.');
        }

        $columns = array_keys($data);
        $quotedColumns = array_map(fn (string $column): string => $this->quoteIdentifier($column), $columns);
        $placeholders = array_map(fn (string $column): string => ':upsert_' . $column, $columns);
        $updates = [];
        $params = [];
        foreach ($data as $column => $value) {
            $params['upsert_' . $column] = $value;
            if (!in_array($column, $conflictColumns, true)) {
                $quotedColumn = $this->quoteIdentifier($column);
                $updates[] = $quotedColumn . ' = EXCLUDED.' . $quotedColumn;
            }
        }

        $conflicts = array_map(
            fn (string $column): string => $this->quoteIdentifier($column),
            $conflictColumns
        );
        $conflictAction = $updates === [] ? 'DO NOTHING' : 'DO UPDATE SET ' . implode(', ', $updates);
        $query = sprintf(
            'INSERT INTO %s (%s) VALUES (%s) ON CONFLICT (%s) %s',
            $this->quoteIdentifier($table),
            implode(', ', $quotedColumns),
            implode(', ', $placeholders),
            implode(', ', $conflicts),
            $conflictAction
        );

        return $this->execute($query, $params)->rowCount();
    }

    /**
     * Deletes rows matching the supplied condition.
     *
     * @param array<string, mixed> $params
     */
    public function delete(string $table, string $where, array $params = []): int
    {
        if (trim($where) === '') {
            throw new InvalidArgumentException('Delete conditions cannot be empty.');
        }

        $query = sprintf('DELETE FROM %s WHERE %s', $this->quoteIdentifier($table), $where);

        return $this->execute($query, $params)->rowCount();
    }

    /**
     * Returns the raw PDO connection for specialized operations.
     */
    public function getConnection(): PDO
    {
        return $this->connection;
    }

    /**
     * Executes a prepared statement with bound values.
     *
     * @param array<string, mixed> $params
     */
    private function execute(string $query, array $params): PDOStatement
    {
        $statement = $this->connection->prepare($query);
        $statement->execute($params);

        return $statement;
    }

    /**
     * Quotes a table or column identifier after validating its format.
     */
    private function quoteIdentifier(string $identifier): string
    {
        $parts = explode('.', $identifier);
        foreach ($parts as $part) {
            if (preg_match('/^[A-Za-z_][A-Za-z0-9_]*$/', $part) !== 1) {
                throw new InvalidArgumentException("Invalid database identifier '{$identifier}'.");
            }
        }

        return implode('.', array_map(fn (string $part): string => '"' . $part . '"', $parts));
    }
}
